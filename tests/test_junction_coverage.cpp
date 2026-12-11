// SPDX-License-Identifier: GPL-3.0-only
// Check the public services at every shared station in the pack, with either table active first.
#include "../firmware/atlas_pro/src/junction_picker.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>
using namespace badge;using namespace ridebook;
using Key=std::tuple<uint32_t,std::string,std::string,uint32_t,std::string,uint32_t,int,int>;
static Key identity(int line,RunKey k,const char* label,PickerRoute r){bool complete=r.from.whole && r.to.whole;
    return {k.date,label,r.from.name,r.from.seconds,r.to.name,r.to.seconds,complete?-2:line,complete?-1:k.run};}
static std::vector<uint8_t> bytes(const char* p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){assert(argc==4);auto travel=bytes(argv[1]),year=bytes(argv[2]),pls=bytes(argv[3]);Book b;FieldTrips f;PickerEnds ends;StationPlaces places;
    assert(b.begin() && f.begin(travel.data(),travel.size()) && places.begin(pls.data(),pls.size()));auto part=b.serviceEnds();assert(ends.open(part.p,part.len));
    struct Site{Anchor anchor;int line;};std::map<uint32_t,std::vector<Site>> groups;Timetable tt;RideSession s;JunctionPicker menu;
    for(int i=0;i<int(f.count());++i){assert(f.open(i,tt,nullptr,0));for(unsigned j=0;j<tt.stations;++j){auto a=tt.anchors[j];groups[places.canonical(a.id)].push_back({a,i});}}
    unsigned stations=0,comparisons=0,expected=0,border=0,translated=0,fail=0;
    for(auto& [id,sites]:groups){if(sites.size()<2)continue;++stations;
        bool aliases=false;for(auto& x:sites)aliases|=x.anchor.id!=sites[0].anchor.id;
        border+=aliases;
        for(uint32_t utc:{1797002220u,1797156240u}){std::set<Key> want;
            for(auto& x:sites){assert(f.open(x.line,tt,nullptr,0));TrainList::Item cursor;
                do{auto page=tt.match({},{},{utc,x.anchor.chain,0,x.anchor.id},{},cursor);
                    for(unsigned j=0;j<page.n;++j){auto k=page.items[j].key;want.insert(identity(x.line,k,tt.label(k.run),ends.route(tt,k,tt.plan(k))));}
                    if(!page.more())break;
                    cursor=page.items[page.n-1];
                }while(true);}
            if(want.empty())continue;
            for(auto& from:sites){assert(f.open(from.line,tt,nullptr,0));auto& a=from.anchor;JunctionLog log;
                // A definite physical platform fix, before the next departure. A large station may have biased provider coordinates.
                auto hit=places.locate(a.east,a.north,7);if(hit.id!=id)continue;
                log.add({utc,1000,{a.east,a.north},{},0,7,id});log.stationEvents({},places);unsigned sheet=0;
                menu.update(f,b,year.data(),year.size(),ends,log,tt,s,1000,sheet,true);assert(menu.complete);
                std::set<Key> got;for(unsigned i=0;i<menu.list.total;++i){auto& r=*menu.row(i);got.insert(identity(r.train.line,r.train.key,r.name,r.route));}
                if(aliases){Evidence measured;assert(measured.add({a.id,utc-60,true}));log.stationEvents(measured,places);
                    for(auto& other:sites)if(a.id!=other.anchor.id){FieldTrips::Table side;assert(f.inspect(other.line,side,nullptr,0));
                        auto q=log.project(f,b,other.line,side.tt,s);assert(q.events.n==1 && q.events.items[0].station==other.anchor.id && q.events.items[0].utc==utc-60);++translated;}
                    log.split(2000);assert(log.last.utc==utc && !log.calls.n);}
                ++comparisons;expected+=want.size();for(auto& k:want)if(!got.count(k)){if(fail++<18)std::cerr<<"Missing "<<std::get<1>(k)<<" from "<<tt.name(a.id)<<" active="<<from.line<<" at "<<utc<<'\n';}
            }
        }
    }
    std::cout<<stations<<" shared station IDs, "<<border<<" with provider aliases; "<<translated<<" translated station events; "<<comparisons<<" source/time combinations; "<<expected<<" service checks, "<<fail<<" missing.\n";
    assert(stations>10 && border && translated && comparisons>70 && expected>500 && !fail);
}
