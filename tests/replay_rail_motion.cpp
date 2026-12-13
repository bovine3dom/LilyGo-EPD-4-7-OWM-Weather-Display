// SPDX-License-Identifier: GPL-3.0-only
// Remove the receiver once and trace the posterior itself. Each test
// starts with a new bank. No inputs or band reads between clock ticks.
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../tools/ridebook/rail_fusion.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace ridebook;
using namespace badge;
static std::vector<uint8_t> file(std::string dir,const char* name){
    std::ifstream f(dir+"/"+name,std::ios::binary);assert(f);
    return {std::istreambuf_iterator<char>(f),{}};
}
struct Audit {
    unsigned cases=0,frames=0,running=0,missing=0,bad=0,jumps=0,retreat=0;
    float worst=0,edge=0;
    void play(const Timetable& tt,RunKey key,const RunPlan& q,unsigned i,int seconds,int delay,int step){
        RideSession s;TunnelAnchor a;RailFusion bank;
        int dir=q.direction();unsigned tick=0xffff8000;
        if(seconds<0){
            StationHint h;h.key=key;h.end=q.n-1;h.at=tick;h.board=h.call=i;
            h.delay=DelayBand::choose(delay);h.lag=h.delay.quantile(.5f);
            h.observed=q.dep(i)-1;h.utcMs=int64_t(h.observed)*1000;s.pin(key,h);
        }else{
            s.pin(key);s.started=true;
            auto p=q.profile(i).at(seconds);
            a.at=tick;a.sigma=9;a.mps=p.mps;a.speedVar=1;
            a.fix={uint32_t(q.dep(i)+seconds+delay),q.stop(i).chain+dir*p.metres,dir,0,a.sigma,p.mps};
        }
        ++cases;float last=0;bool valid=false;
        float old[MotionLaw::Cells+1]{};
        int horizon=std::min(900,int(q.arr(i+1)-q.dep(i))+350);
        for(int elapsed=0;elapsed<=horizon;elapsed+=step){
            auto now=tick+elapsed*1000u;
            auto r=bank.query(tt,s,a,now);
            if(!r.valid()){++bad;continue;}
            auto& e=r.estimate;auto& p=e.point;auto& d=*r.density;
            ++frames;assert(p.chain==d.median());
            if(p.speed>1){++running;if(!e.speedKnown && !std::isfinite(e.meanSpeed))++missing;}
            if(valid){
                float back=dir*(last-p.chain);
                if(back>.25f){
                    ++jumps;
                    if(back>worst){
                        worst=back;
                        printf("median %.2f m back, %s %s to %s, loss %d lag %d t=%d s (%.1f -> %.1f)\n",
                            back,tt.label(key.run),tt.name(q.stop(i).id),tt.name(q.stop(i+1).id),seconds,delay,elapsed,last,p.chain);
                    }
                }
            }
            if(d.n==1){
                for(int j=0;j<=MotionLaw::Cells;++j){
                    float next=d.paths[0].x[j];
                    if(valid && dir*(old[j]-next)>.25f){
                        ++retreat;if(dir*(old[j]-next)>edge){
                            edge=dir*(old[j]-next);
                            printf("cell %d %.2f m back, %s %s to %s, loss %d lag %d t=%d s (%.1f -> %.1f)\n",
                                j,edge,tt.label(key.run),tt.name(q.stop(i).id),tt.name(q.stop(i+1).id),seconds,delay,elapsed,old[j],next);
                        }
                    }
                    old[j]=next;
                }
            }
            valid=true;last=p.chain;
        }
    }
};
int main(int argc,char** argv){
    assert(argc==5);
    unsigned date=std::stoul(argv[2]);int step=std::stoi(argv[4]);assert(step>0);
    auto travel=file(argv[1],"travel.bin"),year=file(argv[1],"year.bin"),
         data=file(argv[1],"speeds.bin"),tracks=file(argv[1],"tracks.bin");
    Book book;assert(book.begin());Part path=book.diagnostic("PATH");
    FieldTrips fields;assert(fields.begin(travel.data(),travel.size()));
    auto crc=record_crc(travel.data(),travel.size());
    assert(fields.loadLimits(data.data(),data.size(),crc,path) && fields.loadTracks(tracks.data(),tracks.size(),crc,path));
    Audit stats;
    for(int i=-1;i<int(fields.count());++i){
        Timetable tt;assert(fields.open(i,tt,year.data(),year.size()));
        std::set<std::tuple<int,int,int>> seen;
        for(int run=0;*tt.label(run);++run){
            RunKey key{run,date};auto q=tt.plan(key);if(q.n<2 || q.typical)continue;
            for(unsigned j=0;j+1<q.n;++j){
                auto a=q.stop(j).id,b=q.stop(j+1).id;
                if(!strcasestr(tt.name(a),argv[3]) && !strcasestr(tt.name(b),argv[3]))continue;
                int seconds=q.arr(j+1)-q.dep(j);
                if(!seen.emplace(a,b,seconds).second)continue;
                if(seen.size()<=3)printf("sample %s %s to %s (%d s)\n",fields.title(i),tt.name(a),tt.name(b),seconds);
                for(int k:{0,2})stats.play(tt,key,q,j,-1,k,step);
                for(int t:{8,seconds/2,seconds-10})if(t>0 && t<seconds)
                    for(int delay:{0,300})stats.play(tt,key,q,j,t,delay,step);
            }
        }
    }
    printf("cases=%u frames=%u invalid=%u moving=%u unreported=%u jumps=%u worst=%.1fm cells_back=%u worst=%.1fm\n",
           stats.cases,stats.frames,stats.bad,stats.running,stats.missing,stats.jumps,stats.worst,stats.retreat,stats.edge);
    return !stats.cases || stats.jumps || stats.bad || stats.missing;
}
