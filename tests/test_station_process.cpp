// SPDX-License-Identifier: GPL-3.0-only
// A long, open running interval isolates motion uncertainty from stops, relief and radio evidence.
#include "../tools/ridebook/rail_fusion.hpp"
#include <cassert>
#include <cstdio>

using namespace ridebook;
namespace {
constexpr uint32_t zero=1797100000,tick=UINT32_MAX-9000;
constexpr RunKey key{17,20261212};
void dwell(){
    Timetable tt;
    DatedCall stops[]={{zero,zero,0,"Start"},{zero+120,zero+120,0,"Missing"},
        {zero+160,zero+160,0,"Short"},{zero+240,zero+240,2,"Passing"},
        {zero+320,zero+320,4,"Request"},{zero+400,zero+410,0,"Timed"},
        {zero+600,zero+600,0,"Terminus"}};
    for(unsigned k=0;k<7;++k)tt.anchors[k]={1+k,float(100*k),0,0};
    assert(tt.bind(key,"Train",stops,7,93));
    auto q=tt.plan(key);
    for(unsigned k=0;k<7;++k){
        assert(q.publishedArr(k)==stops[k].arrival && q.dep(k)==stops[k].departure);
        assert(q.publishedArr(k)-q.arr(k)==(k==1?30:k==2?20:0));
    }
}
void test(int dir){
    Timetable tt;
    DatedCall stops[]={{zero,zero,0,"A"},{zero+3600,zero+3720,0,"B"},{zero+4020,zero+4020,0,"C"}};
    float a=dir>0?0:105000;
    tt.anchors[0]={1,a,0,0};tt.anchors[1]={2,a+dir*100000,0,0};tt.anchors[2]={3,a+dir*105000,0,0};
    assert(tt.bind(key,"Train",stops,3,91));
    auto pin=[](uint32_t t,Relation role,DelayBand band){
        StationHint h;h.board=0;h.call=role==Relation::Next;h.end=2;h.key=key;h.line=0;
        h.utcMs=1000ll*t;h.at=tick;h.observed=t;h.relation=role;
        h.delay=band;h.lag=band.quantile(.5f);
        RideSession s;s.pin(key,h);return s;
    };
    auto ride=pin(zero-1800,Relation::Here,DelayBand::choose(0));
    RailFusion model;
    auto read=[&](uint32_t seconds){
        auto q=model.query(tt,ride,{},tick+1000*seconds);
        assert(q.valid() && q.estimate.scheduleOnly && q.density->n==1 && q.density->total==1);
        assert(q.density->median()==q.estimate.point.chain && sameRun(ride.selected,key));
        return q.estimate;
    };
    for(unsigned t:{0,600,1799,1800}){
        auto e=read(t);
        assert(e.point.chain==a && !e.positionSpread);
    }
    float previous=0;
    for(unsigned t:{180,300,600,1200,2400}){
        auto e=read(1800+t);
        assert(e.positionSpread>previous && e.point.delay==0);
        auto u=tt.plan(key).profile(0).at(t);
        assert(fabsf(dir*(e.point.chain-a)-u.metres)<1);
        previous=e.positionSpread;
        printf("Here +%4u s: median %7.0f m, RMS %5.0f m, ETA spread %4.0f s\n",
               t,dir*(e.point.chain-a),e.positionSpread,e.clockSpread);
    }
    assert(previous>2500);
    // Forecast cells move forward. At the second stop the fast tail
    // must wait at B until release, even if it got there five minutes ago.
    float last[MotionLaw::Cells+1]{};
    for(unsigned t=0;t<=3990;++t){
        auto when=tick+1000*(t+1800);
        auto p=model.query(tt,ride,{},when);assert(p.valid());
        auto& row=p.density->paths[0];
        for(unsigned j=0;j<=MotionLaw::Cells;++j){
            float along=dir*(row.x[j]-a);
            assert(along+.1f>=last[j]);
            if(t<=3720)assert(along<=100000);
            last[j]=along;
        }
    }
    assert(!ride.started && !ride.events.n && !ride.meter.visit_count);
    // Same platform at the same time: waiting for half an hour before
    // departure costs exactly zero running variance. Compare a cold query
    // with an earlier read after timer rollover and many intervening frames.
    RailFusion direct;
    auto shortWait=pin(zero,Relation::Here,DelayBand::choose(0));
    auto point=direct.query(tt,shortWait,{},tick+600000);
    assert(point.valid() && point.estimate.positionSpread==read(2400).positionSpread);
    auto future=model.ahead(tt,ride,{},tick+2400000,25000);
    assert(future.ok && future.chain==read(2425).point.chain);
    // Even an exact report between stations describes the past once
    // time passes. Repeated reads at one tick never add observations.
    for(auto r:{Relation::Previous,Relation::Next}){
        auto mid=pin(zero+600,r,{0,0,1,.5f});RailFusion filter;
        auto initial=filter.query(tt,mid,{},tick);
        assert(initial.valid() && initial.estimate.positionSpread<.1f);
        auto later=filter.query(tt,mid,{},tick+600000);
        auto width=later.estimate.positionSpread;
        assert(later.valid() && width>500);
        assert(filter.at(tt,mid,{},tick+600000).positionSpread==width);
        // A fresh actual position supersedes the moving forecast but
        // does not change train identity or pretend a stop was seen.
        mid.started=true;
        auto pos=later.estimate.point;
        TunnelAnchor fix{{zero+1200,pos.chain,dir},tick+600000,0,0,pos.speed,6};
        auto fresh=filter.query(tt,mid,fix,fix.at);
        assert(fresh.valid() && fresh.estimate.positionSpread<7 && !fresh.estimate.scheduleOnly);
        assert(sameRun(mid.selected,key) && !mid.events.n && !mid.meter.visit_count);
    }
}
}
int main(){dwell();test(1);test(-1);}
