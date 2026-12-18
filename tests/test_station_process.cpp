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
void stands(){
    ObservedStand continuous,cluster;
    auto sample=[&](uint32_t t,float v,float x){
        continuous.observe(t,v,x,0);
        cluster.observe(t,v,x,0,true);
    };
    sample(zero,0,0);sample(zero+4,0,4);
    assert(cluster.duration(zero+4)==4 && continuous.duration(zero+4)==4);
    assert(!cluster.duration(zero+60)); // no observed return yet
    sample(zero+60,0,5);assert(cluster.duration(zero+60)==60 && !continuous.duration(zero+60));
    sample(zero+61,5,8);assert(!cluster.duration(zero+61));
    sample(zero+63,0,15);assert(cluster.duration(zero+63)==63);
    sample(zero+65,0,32);assert(!cluster.duration(zero+65));
    sample(zero+246,0,34);assert(!cluster.duration(zero+246));
    assert(!remainingHold(0,0));
    assert(fabsf(remainingHold(99,0)-100*(sqrtf(2)-1))<.001f);
    assert(remainingHold(99,-1)>remainingHold(99,0) && remainingHold(99,1)<remainingHold(99,0));
}
void responses(){
    StandFilter pause;
    pause.observe(zero,0,0,0,5);
    float start=pause.probability;
    for(unsigned t=1;t<=90;++t)pause.observe(zero+t,0,0,0,5);
    assert(pause.probability>start && pause.probability>.98f && pause.seconds>85);
    auto old=pause;
    pause.observe(zero+4,30,5000,0,5);
    pause.observe(zero+91,NAN,5000,0,5);
    assert(pause.last==old.last && pause.probability==old.probability);
    for(float x:{29.9f,30.1f}){
        auto copy=pause;copy.observe(zero+150,0,x,0,5);
        assert(copy.probability>.95f && copy.seconds>140);
    }
    pause.observe(zero+100,25,200,0,5);
    assert(pause.probability<.01f);
    old.observe(zero+86400,0,1,1,5);
    assert(old.seconds<1 && old.probability<start+.01f);
    assert(!remainingHold(99,0,.2f) && remainingHold(99,-1,.2f)>0);
    auto r=fieldMotion().response;
    assert(r.station(120,5)>0 && r.station(120,5)>r.station(315,5));
    assert(r.station(119.99f,5)-r.station(120.01f,5)<.001f);
    assert(r.station(315,250)>r.station(315,5));
    assert(r.conflict(20,25,1)<.02f && r.conflict(37,25,1)>.99f);
    assert(r.conflict(37,25,1)>r.conflict(37,25,100));
    r.reception={.2f,1,5};
    assert(r.rf(0,0)<r.rf(5,0) && r.rf(5,0)<r.rf(35,0));
    assert(r.rf(0,500)>.99f);
    ClockNoise clock;
    DelayState slow,fast;
    slow.observation(zero,0,20);fast=slow;
    clock.drift=.25f;slow.observation(zero+600,60,20,false,0,clock);
    clock.drift=4;fast.observation(zero+600,60,20,false,0,clock);
    assert(slow.seconds<fast.seconds && slow.variance<fast.variance);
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
    // A measured pause longer than the planned dwell changes only
    // the release law. Arrival time and the measured visit stay intact.
    {
        RideSession s;s.pin(key);s.started=true;
        float x=tt.anchors[1].chain;
        TunnelAnchor fix{{zero+4200,x,dir,0,6,0},tick,2,0,0,6};
        MotionNoise noise;noise.observedStand=600;
        RailFusion ordinary,held(noise);
        auto now=tick+120000;
        auto free=ordinary.query(tt,s,fix,now),waiting=held.query(tt,s,fix,now);
        assert(free.valid() && waiting.valid() && !free.estimate.point.platform);
        assert(waiting.estimate.point.platform && waiting.density->atom(x)>.5f && waiting.density->atom(x)<1);
        assert(!held.at(tt,s,fix,tick+260000).point.platform);
        for(unsigned t=3600;t<=4200;t+=10)s.traffic.observe(zero+t,0,x,0,6);
        RailFusion live(fieldMotion());
        auto learned=live.query(tt,s,fix,now);
        assert(learned.valid() && learned.estimate.point.platform);
        assert(learned.density->atom(x)>.5f && learned.density->atom(x)<1);
        assert(!s.events.n && !s.meter.visit_count);
    }
    // One stop time can have several stopping points. Consecutive
    // projections of a waiting train retain each point in both directions.
    {
        RideSession s;s.pin(key);s.started=true;
        float centre=tt.anchors[1].chain;
        TunnelAnchor before{{zero+3300,centre-dir*1400,dir,0,6,20},tick,0,0,20,6};
        auto n=fieldMotion();
        RailFusion live(n);
        auto at=live.query(tt,s,before,tick);
        assert(at.valid() && at.estimate.positionSpread<7);
        auto q=live.query(tt,s,before,tick+270000);
        assert(q.valid() && q.estimate.point.platform && q.estimate.point.atStation==2);
        auto path=q.density->paths[0];
        assert(path.atStop>.5f && path.sigma>20 && fabsf(path.chain-centre)<1);
        auto next=live.query(tt,s,before,tick+300000);
        assert(next.valid() && next.estimate.point.platform && next.estimate.point.speed==0);
        for(int i=8;i<=16;++i)assert(path.x[i]==next.density->paths[0].x[i]);
        n.stopSigma=0;live.reset(n);
        assert(live.query(tt,s,before,tick+270000).density->atom(centre)>.5f);
        assert(!s.events.n && !s.meter.visit_count);
    }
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
    // Even an exact departure time leaves the actual running pace
    // uncertain. A late report and a report at departure give the same
    // distribution when every trajectory is still between those stops.
    for(auto r:{Relation::Previous,Relation::Next}){
        auto mid=pin(zero+600,r,{0,0,1,.5f});RailFusion filter;
        auto initial=filter.query(tt,mid,{},tick);
        assert(initial.valid() && initial.estimate.positionSpread>500);
        MotionNoise tune;tune.fraction=0;
        RailFusion exact(tune);assert(exact.at(tt,mid,{},tick).positionSpread<.1f);
        tune.fraction=.09f;RailFusion reduced(tune);
        auto narrower=reduced.at(tt,mid,{},tick).positionSpread;
        assert(narrower>0 && narrower<initial.estimate.positionSpread);
        auto start=pin(zero,Relation::Here,mid.hint.delay);
        RailFusion fromStart;
        assert(initial.estimate.positionSpread==fromStart.at(tt,start,{},tick+600000).positionSpread);
        auto onTime=pin(zero+600,r,DelayBand::choose(0));
        RailFusion ordinary;
        auto atReport=ordinary.at(tt,onTime,{},tick);
        assert(atReport.positionSpread==point.estimate.positionSpread && !atReport.precise());
        // The zero-delay atom controls departure time, never an exact
        // position halfway through the run.
        auto now=ordinary.query(tt,onTime,{},tick);
        assert(now.valid() && now.density->atom(atReport.point.chain)<.01f);
        auto later=filter.query(tt,mid,{},tick+600000);
        auto width=later.estimate.positionSpread;
        assert(later.valid() && width>initial.estimate.positionSpread);
        assert(filter.at(tt,mid,{},tick+600000).positionSpread==width);
        // A fresh actual position supersedes the moving forecast but
        // does not change train identity or pretend a stop was seen.
        mid.started=true;
        auto pos=later.estimate.point;
        TunnelAnchor fix{{zero+1200,pos.chain,dir},tick+600000,0,0,pos.speed,6};
        auto fresh=filter.query(tt,mid,fix,fix.at);
        assert(fresh.valid() && fresh.estimate.positionSpread<7 && !fresh.estimate.scheduleOnly);
        assert(sameRun(mid.selected,key) && !mid.events.n && !mid.meter.visit_count);

        // A rider reported A as previous or B as next just before B.
        // Opening the picker takes time. Bound the report at its original
        // instant, then let paths depart B normally.
        auto near=pin(zero+3570,r,DelayBand::choose(0));
        near.hint.utcMs+=30000;near.hint.at+=30000;
        RailFusion arrival;
        auto bracket=arrival.query(tt,near,{},tick);
        assert(bracket.valid() && bracket.estimate.positionSpread>0);
        for(float x:bracket.density->paths[0].x)assert((x-a)*dir<100000);
        auto beyond=arrival.query(tt,near,{},tick+450000);
        assert(beyond.valid() && (beyond.estimate.point.chain-a)*dir>100000);
    }
}
}
int main(){dwell();stands();responses();test(1);test(-1);}
