// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/rail_fusion.hpp"
#include <cassert>
#include <cstdio>

using namespace ridebook;
namespace {
constexpr uint32_t zero=1797100000,tick=UINT32_MAX-9000;
constexpr RunKey key{17,20261212};
void residual(){
    auto law=fieldMotion().dwell;
    assert(law.enabled());
    // Invert the survival integral independently of the quantile code.
    for(float late:{0.f,600.f,2100.f})for(float observed:{0.f,50.f,120.f,360.f}){
        float b=law.scale(late),p=law.probability(late);
        auto integral=[&](float t){
            float r=b/(b+std::max(0.f,t-120));
            return std::max(0.f,120-t)+.5f*b*p*r*r;
        };
        float previous=INFINITY;
        for(int i=0;i<=MotionLaw::Cells;++i){
            float rank=MotionLaw::normal(i);
            float residual=law.wait(rank,late,0,120,observed,true);
            assert(residual>=0 && residual<=previous && std::isfinite(residual));
            previous=residual;
            if(i)assert(fabsf(integral(observed+residual)/integral(observed)-rank)<.00001f);
        }
    }
    // A long wait is more likely among trains observed at a random
    // instant than among all scheduled calls. A missed slot adds risk.
    auto hold=[&](float delay,float load,bool seen){return law.wait(.02f,delay,load,120,0,seen);};
    assert(hold(1800,0,true)>120+hold(1800,0,false));
    assert(hold(1800,0,true)>hold(0,0,true));
    assert(hold(1800,1,true)>hold(1800,0,true));
    assert(hold(0,1,true)>hold(0,0,true));
    assert(hold(1800,1,true)-hold(1800,0,true)>hold(0,1,true)-hold(0,0,true));
    // Identical opposing paths across adjacent blocks share a single wait.
    uint8_t load[]={128,128};
    MeetHold meet{load,.02f};meet.dwell=&law;meet.delay=1800;
    assert(meet.release(0,120,120,false,0,0)>120);
    assert(fabsf(meet.release(1,120,120,false,0,0)-120)<.001f);
    MeetHold early{};early.dwell=&law;
    assert(early.release(0,120,120,true,900,-600)==120);
}
void test(int dir){
    Timetable tt;
    DatedCall stops[]={{zero,zero,0,"A"},{zero+300,zero+330,0,"B"},
                       {zero+630,zero+660,0,"C"},{zero+960,zero+960,0,"D"}};
    for(unsigned i=0;i<4;++i)tt.anchors[i]={i+1,4000.f*(dir>0?i:3-i),0,0};
    assert(tt.bind(key,"Train",stops,4,91));
    auto q=tt.plan(key);
    float b=q.stop(1).chain;
    // One receiver sample at the platform. Keep a tail beyond the
    // scheduled dwell in BOTH directions, also without a context table.
    {
        RideSession s;s.pin(key);s.started=true;
        auto n=fieldMotion();
        TunnelAnchor a{{zero+330+1800,b,dir,0,6,0},tick,2,0,0,6};
        auto wait=[&](){
            RailFusion filter(n);
            auto at=filter.query(tt,s,a,tick);assert(at.valid() && at.density->atom(b)>.99f);
            auto p=filter.query(tt,s,a,tick+180000);
            assert(p.valid() && p.estimate.point.chain==p.density->median());
            float mass=p.density->atom(b);
            assert(mass>0 && mass<.5f && !s.events.n && !s.meter.visit_count);
            assert(filter.query(tt,s,a,tick+300000).density->atom(b)<=mass);
            assert(filter.query(tt,s,a,tick+180000).density->atom(b)==mass);
            return mass;
        };
        float base=wait();
        uint8_t busy[]={0,255,0};MeetService other{tt.tag,key,busy,3};n.meets=&other;
        assert(wait()>base);
        ++other.key.date;assert(wait()==base);
        --other.key.date;--other.legs;assert(wait()==base);
        ++other.legs;++other.tag;assert(wait()==base);
    }
    // The tight input isolates the effect of traffic after departure.
    auto start=[&](int delay){
        StationHint h;h.board=h.call=0;h.end=3;h.key=key;h.line=0;
        h.utcMs=1000ll*(zero+delay);h.at=tick;h.observed=zero+delay;
        h.delay={delay,delay,delay+1,.5f};
        RideSession s;s.pin(key,h);return s;
    };
    uint8_t values[]={255,128,128};
    MeetService load{tt.tag,key,values,3};
    // The projected call sheet and the map use the same release law.
    // The rider already gave the first departure. Later calls may slip.
    {
        auto n=fieldMotion();n.fraction=0;n.meets=&load;
        auto s=start(1800);RailFusion filter(n);
        assert(filter.at(tt,s,{},tick+90000).positionSpread<.1f);
        auto after=filter.query(tt,s,{},tick+390000);
        assert(after.valid() && after.density->atom(b)>0);
        CallTimes calls[MotionLaw::Cells][4]{};unsigned rows=0;
        filter.events(tt,s,{},tick+390000,[&](float){return calls[rows++];});
        assert(rows==MotionLaw::Cells);
        for(unsigned i=0;i<rows;++i){
            assert(calls[i][0].departure==zero+1800);
            assert(calls[i][1].arrival==zero+2100);
            assert(calls[i][1].departure>=zero+2130);
            if(i)assert(calls[i][1].departure<=calls[i-1][1].departure);
        }
        assert(calls[0][1].departure>zero+2190 && calls[rows-1][1].departure==zero+2130);
        stops[1].flags=2;stops[1].arrival=stops[1].departure;
        filter.reset();
        assert(filter.at(tt,s,{},tick+390000).positionSpread<.1f);
        stops[1].flags=0;stops[1].arrival=zero+300;
    }
    // Isolate crossing waits from the ordinary motion process.
    MotionNoise quietTrack;quietTrack.fraction=0;
    MotionNoise tuned=quietTrack;tuned.meets=&load;
    auto now=tick+390000;
    auto ride=start(1800);
    RailFusion plain(quietTrack);
    auto base=plain.query(tt,ride,{},now);
    assert(base.valid() && base.density->atom(b)==0 && base.estimate.positionSpread<.1f);
    auto mass=[&](){
        RailFusion model(tuned);
        auto p=model.query(tt,ride,{},now);
        assert(p.valid() && p.density->n==1 && p.estimate.point.chain==p.density->median());
        assert(p.estimate.point.chain==base.estimate.point.chain && p.estimate.point.delay==base.estimate.point.delay);
        return p.density->atom(b);
    };
    // A different day, graph or call count cannot reuse this sheet.
    ++load.key.date;assert(mass()==0);--load.key.date;
    ++load.tag;assert(mass()==0);--load.tag;
    --load.legs;assert(mass()==0);++load.legs;
    values[1]=0;assert(mass()==0);
    values[1]=64;float quiet=mass();
    values[1]=128;float busy=mass();
    assert(quiet>0 && busy>quiet && busy<.25f);
    // Same hour, same count, different crossing time. Knot six
    // corresponds to +30 minutes in this trajectory.
    uint8_t timing[21]{};
    timing[7+6]=240;timing[7+3]=15;
    load.timing=timing;
    auto clash=mass();
    timing[7+3]=240;
    auto clear=mass();
    assert(clash>busy && clear<busy);
    std::printf("Holding hourly traffic fixed: P(at B) %.3f in a clash, %.3f in a gap.\n",clash,clear);
    load.timing=nullptr;
    RailFusion bank(tuned);
    auto first=bank.query(tt,ride,{},tick+135000);
    assert(first.valid() && first.estimate.positionSpread<.1f);
    auto p=bank.query(tt,ride,{},now);
    assert(p.estimate.clockSpread>10 && p.estimate.positionSpread>50);
    auto quantile=p.density->paths[0];
    assert(quantile.high>=b && quantile.low<=b && p.density->atom(b)==busy);
    auto again=bank.query(tt,ride,{},now);
    assert(again.density->atom(b)==busy && !ride.events.n && !ride.meter.visit_count);
    // Keep an on-time train, a passing point and the rider's first release intact.
    auto punctual=start(0);
    RailFusion control(tuned);
    assert(control.query(tt,punctual,{},now).estimate.positionSpread<.1f);
    stops[1].flags=2;
    stops[1].arrival=stops[1].departure;
    control.reset();
    assert(control.query(tt,ride,{},now).estimate.positionSpread<.1f);
    stops[1].flags=0;stops[1].arrival=zero+300;
    // The next open-sky report favours a platform over a tunnel beyond B.
    float split=b+dir*250;
    RailPortals::End ends[]={{split,dir>0?RailPortals::Open:RailPortals::Bore},
                             {12001,dir>0?RailPortals::Bore:RailPortals::Open}};
    RailPortals map;RailRadio rf;
    assert(map.bind(ends,2) && rf.sample(now,0,1,9,8,7,0));
    RailFusion::condition(tt,ride,{},now,rf,map,tuned);
    auto updated=bank.query(tt,ride,{},now);
    auto held=updated.density->atom(b);
    assert(updated.estimate.reports==1 && held>busy && updated.estimate.point.chain==updated.density->median());
    RailFusion::condition(tt,ride,{},now,rf,map,tuned);
    assert(bank.query(tt,ride,{},now).density->atom(b)==held);
    // A new receiver fix downstream of B consumes that risk. It cannot
    // manufacture another wait at B, or move the anchor backwards.
    ride.started=true;
    auto at=q.profile(1).at(60);
    TunnelAnchor fix{{zero+390+1800,b+dir*at.metres,dir,0,6,at.mps},now,0,0,at.mps,6};
    auto fresh=bank.query(tt,ride,fix,now);
    assert(fresh.valid() && fresh.density->atom(b)==0 && fresh.estimate.reports==0);
    assert(fabsf(fresh.estimate.point.chain-fix.fix.chain)<1 && fresh.estimate.positionSpread<7);
    std::printf("Opposing exposure (%+d): 60 s after departure, P(at B) %.3f / %.3f; with open sky %.3f.\n",
                dir,quiet,busy,held);
}
}
int main(){
    uint8_t load[]={128,128,255};
    MeetHold wait{load,.1f};
    assert(wait.extra(0,-100)==0 && wait.extra(0,0)==0);
    float first=wait.extra(0,1800);
    assert(first>0 && first<180 && wait.extra(1,1800+first)<.001f);
    assert(wait.extra(2,1800+first)>0 && wait.added<=180);
    uint8_t alternating[]={240,240,240,240,240,240,240};
    // Sweep the offsets and the tail, including the end of the profile.
    for(float u:{0.f,.01f,.05f,.1f,.2f,.3f,.5f}){
        float previous=0;
        for(int lag=0;lag<=4500;++lag){
            MeetHold hold{load,u,0,alternating};
            float release=lag+hold.extra(0,lag);
            assert(release>=previous && release>=lag && release<=lag+180);
            previous=release;
        }
    }
    residual();test(1);test(-1);
}
