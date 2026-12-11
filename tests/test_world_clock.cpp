// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/badge_clock.h"
#include <cassert>
#include <fstream>
#include <vector>
#include <zlib.h>
using namespace badge;
int main(int argc,char** argv){
    assert(argc==2);std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> b{std::istreambuf_iterator<char>(f),{}};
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
    assert(z.offset(ch,1774745940)==60 && z.offset(ch,1774746000)==120 && z.offset(ch,1792889940)==120 && z.offset(ch,1792890000)==60);
    assert(z.offset(ch,0)==WorldZones::Unknown && z.locate(NAN,0)<0 && z.locate(0,200)<0);
    int ma=z.locate(33.59,-7.6);assert(z.offset(ma,1772323200)==0 && z.offset(ma,1782864000)==60);
    assert(!z.begin(raw.data(),4));std::puts("Worldwide GPS zones, DST, quarter hours, Ramadan and border hysteresis passed.");
}
