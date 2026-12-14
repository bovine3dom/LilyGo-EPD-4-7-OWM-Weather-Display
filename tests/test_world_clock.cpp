// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/badge_clock.h"
#include <cassert>
#include <fstream>
#include <vector>
#include <zlib.h>
using namespace badge;
int main(int argc,char** argv){
    assert(argc==2 || argc==3);std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> b{std::istreambuf_iterator<char>(f),{}};
    assert(b.size()>=8 && !memcmp(b.data(),"ZLB1",4));uint32_t n=0;memcpy(&n,b.data()+4,4);
    std::vector<uint8_t> raw(n);unsigned long size=n;assert(uncompress(raw.data(),&size,b.data()+8,b.size()-8)==Z_OK && size==n);
    WorldZones z;assert(z.begin(raw.data(),size));ZoneLatch latch;
    struct Site{double y,x;int winter,summer;};
    for(auto p:{Site{47.378,8.54,60,120},Site{46.85,9.53,60,120},Site{51.51,-.12,0,60},Site{60.17,24.94,120,180},
                Site{38.88,-7.16,0,60},Site{38.88,-6.97,60,120},Site{40.75,-73.99,-300,-240},Site{27.72,85.32,345,345},
                Site{-34.93,138.6,630,570},Site{-43.95,-176.54,825,765}}){
        int id=z.locate(p.y,p.x);assert(id>=0 && *z.name(id));
        if(z.offset(id,1796857200)!=p.winter || z.offset(id,1782864000)!=p.summer){
            std::fprintf(stderr,"%s %.3f,%.3f: %d / %d\n",z.name(id),p.y,p.x,z.offset(id,1796857200),z.offset(id,1782864000));return 1;}
    }
    auto ch=z.locate(47.37,8.55),uk=z.locate(51.50,-.13);assert(ch!=uk && latch.fix(ch,1) && latch.id==ch);
    assert(!latch.fix(uk,2) && !latch.fix(uk,2) && !latch.fix(ch,3) && latch.id==ch);
    assert(!latch.fix(uk,4) && latch.fix(uk,5) && latch.id==uk && !latch.fix(-1,5000));
    // An automatic connection can arrive between two good positions.
    // Keep both the pending vote and the separate map-only zone.
    ZoneLatch trip;trip.handset(ch,false);assert(trip.display()==ch);
    assert(!trip.fix(ch,1));trip.projected=uk;
    assert(!trip.fix(uk,100));
    trip.handset(ch,false);
    assert(trip.id==ch && trip.display()==uk && trip.fix(uk,102));
    trip.handset(ch,false);assert(trip.display()==uk && trip.projected<0);
    trip.projected=ch;assert(!trip.fix(uk,103) && trip.display()==uk);
    trip.handset(ch,true);assert(trip.display()==ch && trip.id==ch);
    assert(z.offset(ch,1774745940)==60 && z.offset(ch,1774746000)==120 && z.offset(ch,1792889940)==120 && z.offset(ch,1792890000)==60);
    assert(z.offset(ch,0)==WorldZones::Unknown && z.locate(NAN,0)<0 && z.locate(0,200)<0);
    int ma=z.locate(33.59,-7.6);assert(z.offset(ma,1772323200)==0 && z.offset(ma,1782864000)==60);
    if(argc==3){
        std::ifstream pages(argv[2],std::ios::binary);std::vector<uint8_t> data{std::istreambuf_iterator<char>(pages),{}};
        WorldZones pg;std::vector<uint8_t> buf(WorldZones::Scratch);
        auto inflate=[](uint8_t* dest,size_t n,const uint8_t* src,size_t len){
            unsigned long bytes=n;return uncompress(dest,&bytes,src,len)==Z_OK && bytes==n;};
        assert(!pg.begin(data.data(),data.size(),nullptr,inflate));
        // A damaged transition table must leave the reader unusable.
        data.back()^=1;
        assert(!pg.begin(data.data(),data.size(),buf.data(),inflate) && pg.locate(47,8)<0);
        data.back()^=1;
        assert(pg.begin(data.data(),data.size(),buf.data(),inflate));
        // Follow each shared subtree once. Check its four children through the actual coordinate reader.
        auto section=[&](const char* key){
            for(unsigned i=0;i<raw[6];++i){
                auto p=raw.data()+8+16*i;if(!memcmp(p,key,4))return p;
            }
            assert(false);return raw.data();
        };
        auto u32=[](const uint8_t* p){uint32_t v;memcpy(&v,p,4);return v;};
        auto roots=raw.data()+u32(section("ROOT")+4);unsigned zones=u32(section("ZONE")+8)/4;
        unsigned cells=0;
        std::vector<uint8_t> seen[6];const uint8_t* nodes[6];
        for(int i=0;i<6;++i){
            char label[]="NOD0";label[3]+=i;auto p=section(label);
            nodes[i]=raw.data()+u32(p+4);seen[i].resize(u32(p+8)/8);
        }
        auto visit=[&](auto& self,int x,int y,int level,const uint8_t* ref)->void{
            auto id=ref[0]+256u*ref[1];
            if(id<zones){
                auto lon=(x+.5)/64-180,lat=90-(y+.5)/64;
                assert(pg.locate(lat,lon)==int(id) && pg.offset(id,1796857200)==z.offset(id,1796857200));
                ++cells;return;
            }
            id-=zones;assert(level>=0 && id<seen[level].size());
            if(seen[level][id])return;
            seen[level][id]=1;
            for(int q=0;q<4;++q)self(self,x+((q&1)<<level),y+((q>>1)<<level),
                                     level-1,nodes[level]+8*id+2*q);
        };
        for(int lat=0;lat<180;++lat)for(int lon=0;lon<360;++lon)
            visit(visit,lon*64,lat*64,5,roots+2*(lat*360+lon));
        for(auto& flags:seen)assert(std::find(flags.begin(),flags.end(),0)==flags.end());
        std::printf("Verified %u clock cells against the original. ",cells);
        std::printf("Mapped zones: %zu flash bytes, %u scratch bytes instead of %u.\n",data.size(),WorldZones::Scratch,n);
    }
    assert(!z.begin(raw.data(),4));std::puts("Worldwide GPS zones, DST, quarter hours, Ramadan and border hysteresis passed.");
}
