// SPDX-License-Identifier: GPL-3.0-only
// Cross-check the badge's flash terrain against the separate European Z11 rail file.
#include "../firmware/atlas_pro/src/flash_skyline.h"
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../tools/ridebook/rail_radio.hpp"
#include "../tools/field_atlas/sky_tiles.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <vector>

using Bytes=std::vector<uint8_t>;
Bytes bytes(const std::string& path){
    std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};
}
// Optional binary input: 32 final GPS positions per epoch, ECEF metres.
using Epoch=std::array<ridebook::sky::Vec,32>;
static_assert(sizeof(Epoch)==32*3*4);
struct Opportunities {
    unsigned epochs=0,blocked=0,eligible=0,opposite=0,rotated=0,both=0;
    void sample(badge::FlashSkyline& scan,badge::Terrain& dem,field::V p,const std::vector<Epoch>& history){
        ridebook::sky::Site observer(9+p.x/(111320.f*.68072087f),47.1f+p.y/111132.f);
        auto different=[&](int j){return scan.result[j].clear+scan.result[j].blocked>0;};
        for(auto& row:history){
            scan.n=0;
            for(auto& xyz:row){
                auto b=observer.bearing(xyz*(1/26560000.f));
                if(b.el>=5)scan.add(lroundf(b.az),lroundf(b.el),0);
            }
            assert(scan.step(dem)); // score new directions against the same three frozen profiles
            ++epochs;blocked+=scan.result[0].blocked>0;rotated+=different(3);
            eligible+=scan.sites[1].valid || scan.sites[2].valid;
            opposite+=different(1) || different(2);both+=different(1) && different(2);
        }
    }
    void add(const Opportunities& v){
        epochs+=v.epochs;blocked+=v.blocked;rotated+=v.rotated;
        eligible+=v.eligible;opposite+=v.opposite;both+=v.both;
    }
};
struct Results {
    Opportunities opportunities;
    unsigned sites=0,all=0,some=0,reference=0,valid=0,common=0,within=0,maxTiles=0;
    unsigned errors[91]{};
    int quantile(unsigned p)const{
        unsigned n=0;
        for(int i=0;i<=90;++i)if(100*(n+=errors[i])>=common*p)return i;
        return -1;
    }
    void report(const char* label)const{
        auto& a=opportunities;
        if(a.epochs)printf("%s epochs=%u blocked=%u rotated=%u eligible=%u opposite=%u both=%u\n",
            label,a.epochs,a.blocked,a.rotated,a.eligible,a.opposite,a.both);
        printf("%s sites=%u complete=%u partial=%u empty=%u rays=%u/%u exact_reference_sites=%u "
               "common_rays=%u within_5=%u p50=%d p95=%d max_tiles=%u\n",label,sites,all,some-all,sites-some,
               valid,sites*72,reference,common,within,quantile(50),quantile(95),maxTiles);
    }
};
int main(int argc,char** argv){
    assert(argc==4 || argc==5);
    std::vector<Epoch> history;
    if(argc==5){
        std::ifstream f(argv[4],std::ios::binary);assert(f);
        Epoch e;while(f.read((char*)&e,sizeof(e)))history.push_back(e);
        assert(f.eof() && !f.gcount() && !history.empty());
    }
    std::string app=std::string(argv[1])+"/";
    auto book=bytes(app+"travel.bin"),graph=bytes(app+"swiss.bin"),blob=bytes(app+"portals.bin");
    auto core=bytes(app+"terrain.bin"),detail=bytes(argv[2]);
    badge::Terrain dem;badge::FlashSkyline scan;
    assert(dem.core.open({core.data(),core.size()}) && dem.detail.open({detail.data(),detail.size()}));
    badge::FieldTrips fields;ridebook::RailPortals map;
    assert(fields.begin(book.data(),book.size()));
    assert(map.open(blob.data(),blob.size(),badge::mapCrc(book.data(),book.size()),badge::mapCrc(graph.data(),graph.size()),fields.count()));
    std::ifstream sky(argv[3],std::ios::binary|std::ios::ate);assert(sky);
    auto read=[&](uint32_t off,void* p,size_t n){return bool(sky.seekg(off).read((char*)p,n));};
    field::sky::Reader reader;assert(reader.open(sky.tellg(),read,badge::mapCrc));
    Results total,south;
    for(unsigned line=0;line<fields.count();++line){
        Results route;
        for(float s=500;s<fields.length(line);s+=1000){
            scan.reset();field::V centre{};
            for(int j=0;j<3;++j){
                float at=s+(j==0?0:j==1?-2000:2000);
                auto a=map.at(line,at);
                if(a.kind!=ridebook::RailPortals::Open || at-a.lo<100 || a.hi-at<100)continue;
                auto p=fields.pose(line,at,1,0,field::Coasting).p;
                scan.sites[j].begin(p.x,p.y);
                if(!j)centre=p;
            }
            if(!scan.sites[0].active)continue;
            while(!scan.step(dem))assert(scan.tiles<60);
            // The chosen cell must match exactly. A neighbouring cell can be across a cliff.
            field::sky::Profile ref;
            bool ok=reader.lookup(lroundf(centre.x/96),lroundf(centre.y/96),ref,read,badge::mapCrc);
            Opportunities data;
            data.sample(scan,dem,centre,history);
            for(auto r:{&route,&total,&south}){
                if(r==&south && centre.y>(44.5-47.1)*111132)continue;
                r->opportunities.add(data);
                ++r->sites;r->maxTiles=std::max<unsigned>(r->maxTiles,scan.tiles);
                auto& h=scan.sites[0];r->all+=h.valid==72;r->some+=h.valid>0;r->valid+=h.valid;
                if(!ok)continue;
                ++r->reference;
                for(int k=0;k<72;++k)if(ref.degrees[k]!=255 && h.angles[k]!=255){
                    int d=abs(ref.degrees[k]-h.angles[k]);++r->common;++r->errors[d];r->within+=d<=5;
                }
            }
        }
        route.report(fields.title(line));
    }
    south.report("Below 44.5N");total.report("All");
    assert(total.common>1000 && south.common>100 && !dem.grid.cached);
    assert(total.all==total.sites && total.within*100>=99*total.common);
    if(!history.empty())assert(total.opportunities.epochs==history.size()*total.sites && south.opportunities.opposite);
}
