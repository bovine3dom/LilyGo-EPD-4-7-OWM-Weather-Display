// SPDX-License-Identifier: GPL-3.0-only
// Replay a whole service date with the badge decoder and posterior.
// Compare a cold From/To start with losing an ideal fix on each leg.
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../tools/ridebook/rail_fusion.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace ridebook;
using namespace badge;
static std::vector<uint8_t> file(std::string dir,const char* name){
    std::ifstream f(dir+"/"+name,std::ios::binary);assert(f);
    return {std::istreambuf_iterator<char>(f),{}};
}

// Compare with the uninterrupted profile only within this same leg.
// Store counts and the worst reproducer, never a trace of every frame.
struct Horizon {
    static constexpr int Ages[]={10,60,300,1200};
    int n=0,over25=0,over100=0,over500=0;
    float worst=0;
    double sum=0;
    std::string example;
    void sample(float delta,const Timetable& tt,RunKey key,int line,unsigned leg,int t){
        ++n;sum+=delta;
        float gap=fabsf(delta);
        over25+=gap>25;over100+=gap>100;over500+=gap>500;
        if(gap>worst){
            worst=gap;
            example=std::string(tt.label(key.run))+" line="+std::to_string(line)+" run="+std::to_string(key.run)+
                    " leg="+std::to_string(leg)+" loss_s="+std::to_string(t);
        }
    }
    void add(const Horizon& h){
        n+=h.n;sum+=h.sum;over25+=h.over25;over100+=h.over100;over500+=h.over500;
        if(h.worst>worst){worst=h.worst;example=h.example;}
    }
    void show(int age)const{
        if(n)printf("%4ds %9d cases, mean signed %+7.1fm, >25m %d, >100m %d, >500m %d, worst %.1fm %s\n",
                    age,n,sum/n,over25,over100,over500,worst,example.c_str());
    }
};
struct Counts {
    Horizon horizon[std::size(Horizon::Ages)];
    int runs=0,frames=0,missing=0,bad=0,back=0,early=0,checks=0,large=0;
    float worst=0;
    std::string slowest;
    void add(const Counts& c){
        runs+=c.runs;frames+=c.frames;missing+=c.missing;bad+=c.bad;
        back+=c.back;early+=c.early;checks+=c.checks;large+=c.large;
        for(unsigned k=0;k<std::size(horizon);++k)horizon[k].add(c.horizon[k]);
        if(c.worst>worst){worst=c.worst;slowest=c.slowest;}
    }
    void show(const char* line)const{
        printf("%-19s %5d %8d %7d %5d %5d %5d %7d %5d %7.1f %s\n",
               line,runs,frames,missing,bad,back,early,checks,large,worst,slowest.c_str());
    }
};
static void play(Counts& c,Timetable& tt,int line,RunKey key,const RunPlan& q,unsigned button,int step){
    const int dir=q.direction();
    const float orig=q.stop(0).chain,dest=q.stop(q.n-1).chain;
    StationHint h;h.key=key;h.line=line;h.end=q.n-1;h.at=100;
    h.delay=DelayBand::choose(button);h.lag=h.delay.quantile(.5f);
    h.observed=q.dep(0)-1;h.utcMs=int64_t(h.observed)*1000;
    RideSession s;s.pin(key,h);RailFusion bank;
    float last=orig;
    // Before each ordinary departure check all the probability, including
    // both ends of the band. Sample the in-between trajectory in time order.
    int64_t time=h.observed;
    for(unsigned j=0;j<q.n;++j){
        const bool end=j+1==q.n;
        int64_t until=end?q.arr(j)+h.lag:q.dep(j)-1;
        if(!end && !departureRule(q,j).utc)continue;
        while(time<=until){
            const auto now=h.at+uint32_t(time-h.observed)*1000;
            auto e=bank.at(tt,s,{},now);auto d=bank.current(tt,s,{},now);
            ++c.frames;
            if(!d || !d->n || d->partial || !e.point.ok)++c.missing;
            else{
                auto& f=e.point;auto& p=d->paths[0];
                if(!e.scheduleOnly || d->n!=1 || !sameRun(p.key,key) || f.dir!=dir ||
                   !std::isfinite(f.chain) || !std::isfinite(f.speed) || f.speed<0 ||
                   !std::isfinite(e.positionSpread) || !(d->total>0) ||
                   f.chain!=d->median() || p.low<std::min(orig,dest)-.1f ||
                   p.high>std::max(orig,dest)+.1f || !std::is_sorted(p.x,p.x+PositionDensity::N+1))++c.bad;
                if((f.chain-last)*dir<-.1f)++c.back;
                last=f.chain;
                if(time==until){
                    if(!end){
                        ++c.checks;
                        float x=q.stop(j).chain;
                        if((dir>0?1-d->below(x,true):d->below(x))>1.e-6f)++c.early;
                    }else if(!button){
                        // Metres short at the published arrival, not a measured delay.
                        float gap=(dest-f.chain)*dir;
                        if(gap>1000)++c.large;
                        if(gap>c.worst){c.worst=gap;c.slowest=tt.label(key.run);}
                    }
                }
            }
            if(time==until){++time;break;}
            time=std::min(time+step,until);
        }
    }
}

// Simulate a perfect fix at a known point on the published profile. After
// the fix the model has only the pinned train and that one observation.
// The reference is a consistency check, not an independent field sample.
static void outage(Counts& c,Timetable& tt,int line,RunKey key,const RunPlan& q,int step){
    const int dir=q.direction();
    for(unsigned j=0;j+1<q.n;++j){
        auto leg=q.profile(j);float orig=q.stop(j).chain;
        for(int t=10;t+10<leg.duration;t+=step){
            auto initial=leg.at(t);
            if(initial.mps<1 || initial.metres<1 || leg.span-initial.metres<1)continue;
            TunnelAnchor a;
            a.at=12345;a.sigma=8;a.speedVar=.25f;a.mps=initial.mps;
            a.fix={uint32_t(q.dep(j)+t),orig+dir*initial.metres,dir,0,a.sigma,a.mps};
            RideSession s;s.pin(key);s.started=true;
            RailFusion bank;
            auto rule=departureRule(q,j+1);
            int dep=rule.utc?int(rule.utc-a.fix.utc-1):-1;
            std::array<int,2+std::size(Horizon::Ages)> ages={0,dep};
            std::copy(std::begin(Horizon::Ages),std::end(Horizon::Ages),ages.begin()+2);
            std::sort(ages.begin(),ages.end());
            float last=a.fix.chain;
            int prev=-1;
            for(int age:ages){
                if(age<0 || age==prev)continue;
                prev=age;
                uint32_t now=a.at+age*1000;
                auto e=bank.at(tt,s,a,now);auto d=bank.current(tt,s,a,now);
                ++c.frames;
                if(!d || !d->n || d->partial || !e.point.ok){++c.missing;continue;}
                auto& f=e.point;
                if(e.scheduleOnly || !sameRun(d->paths[0].key,key) || f.dir!=dir ||
                   !std::isfinite(f.chain) || !std::isfinite(f.speed) || f.speed<0 ||
                   !std::isfinite(e.positionSpread) || !(d->total>0) ||
                   f.chain!=d->median() || (!age && fabsf(f.chain-a.fix.chain)>.1f))++c.bad;
                if((f.chain-last)*dir<-.1f)++c.back;
                last=f.chain;
                if(age==dep){
                    ++c.checks;
                    float x=q.stop(j+1).chain;
                    if((dir>0?1-d->below(x,true):d->below(x))>1.e-6f)++c.early;
                }
                if(t+age<=leg.duration)for(unsigned k=0;k<std::size(Horizon::Ages);++k){
                    if(age!=Horizon::Ages[k])continue;
                    float delta=dir*(f.chain-orig)-leg.at(t+age).metres;
                    c.horizon[k].sample(delta,tt,key,line,j,t);
                }
            }
        }
    }
}

int main(int argc,char** argv){
    bool loss=argc==5 && std::string(argv[3])=="loss";
    if(argc!=5 || (!loss && std::string(argv[3])!="board")){
        fprintf(stderr,"usage: %s APP_DIR YYYYMMDD board|loss STEP_SECONDS\n",argv[0]);return 2;
    }
    unsigned date=std::stoul(argv[2]);int step=std::stoi(argv[4]);assert(step>0);
    auto travel=file(argv[1],"travel.bin"),year=file(argv[1],"year.bin"),
         data=file(argv[1],"speeds.bin"),tracks=file(argv[1],"tracks.bin");
    Book book;assert(book.begin());Part path=book.diagnostic("PATH");
    FieldTrips fields;assert(fields.begin(travel.data(),travel.size()));
    auto crc=record_crc(travel.data(),travel.size());
    assert(fields.loadLimits(data.data(),data.size(),crc,path));
    assert(fields.loadTracks(tracks.data(),tracks.size(),crc,path));
    Counts total;
    printf("section              runs   frames missing   bad  back early  checks  %s worst_m service\n",loss?">25m":">1km");
    for(int i=-1;i<int(fields.count());++i){
        Timetable tt;assert(fields.open(i,tt,year.data(),year.size()));Counts c;
        for(int run=0;*tt.label(run);++run){
            RunKey key{run,date};auto q=tt.plan(key);if(q.n<2 || q.typical)continue;
            ++c.runs;
            if(loss)outage(c,tt,i,key,q,step);
            else for(unsigned k=0;k<DelayBand::Count;++k)play(c,tt,i,key,q,k,step);
        }
        if(loss){
            c.large=c.horizon[0].over25;c.worst=c.horizon[0].worst;c.slowest=c.horizon[0].example;
        }
        c.show(fields.title(i));total.add(c);
    }
    total.show("all");
    for(unsigned k=0;k<std::size(Horizon::Ages);++k)total.horizon[k].show(Horizon::Ages[k]);
    return !total.runs || total.early || total.bad || total.missing || total.back;
}
