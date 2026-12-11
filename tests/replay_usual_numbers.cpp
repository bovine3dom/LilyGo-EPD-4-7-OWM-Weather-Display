// SPDX-License-Identifier: GPL-3.0-only
// Replay a batch of measured stop logs against a held-out card. Only the test oracle knows the true number.
#include "../tools/ridebook/station_ride.hpp"
#include <fstream>
#include <iostream>
#include <string>
using namespace ridebook::sd;
int main(int argc,char** argv){
    if(argc!=3)return 2;
    std::ifstream f(argv[1],std::ios::binary|std::ios::ate);if(!f)return 2;
    auto size=uint64_t(f.tellg());auto rd=[&](uint32_t pg,uint8_t* dst){f.clear();f.seekg(uint64_t(pg)*4096);return bool(f.read(reinterpret_cast<char*>(dst),4096));};
    std::string hash=argv[2];if(hash.size()!=64)return 2;uint8_t ed[32];for(int i=0;i<32;++i)ed[i]=std::stoul(hash.substr(2*i,2),nullptr,16);
    static StationCard card;static StationSearch search;
    if(!card.open(rd,size,ed) || !card.hasCivilClock())return 2;
    unsigned n;std::string number;
    while(std::cin>>n>>number){
        if(!n || n>StationSearch::History)return 2;
        Observation obs[StationSearch::History];
        for(unsigned j=0;j<n;++j){if(!(std::cin>>obs[j].lat>>obs[j].lon>>obs[j].utc))return 2;obs[j].event=j?Event::Arrival:Event::Departure;}
        StationRide ride;Answer a;Detail footer;
        if(!ride.restore(obs,n) || ride.matches(card,search,rd,400,300,900,a)!=Status::Ok || a.usual!=a.total)return 2;
        if(a.total && (!ride.suggestion(card,rd,footer) || footer.basis!=Basis::Usual))return 2;
        auto reads=card.stats.reads;ride.gap();
        if(ride.matches(card,search,rd,400,300,900,a)!=Status::Ok || (a.total && !ride.suggestion(card,rd,footer)) || card.stats.reads!=reads)return 2;
        unsigned correct=0;bool top=false;int delta=0;unsigned offset=0;
        while(a.shown){
            for(unsigned k=0;k<a.shown;++k){
                Detail d;if(!describe(card,rd,a.best[k],d) || d.basis!=Basis::Usual)return 2;
                std::string label=d.label;auto pos=label.find_last_of(' ');if(pos!=std::string::npos)label.erase(0,pos+1);
                if(!d.occurrenceUnknown && label==number){++correct;delta=a.best[k].at.delta;if(!offset && !k)top=true;}
            }
            offset+=a.shown;if(offset==a.total)break;
            auto after=a.best[a.shown-1];if(search.query(card,rd,obs,n,400,300,900,a,&after)!=Status::Ok || !a.shown)return 2;
        }
        std::cout<<a.total<<' '<<correct<<' '<<top<<' '<<delta<<'\n';
    }
    return std::cin.eof()?0:2;
}
