// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/tunnel_forecast.hpp"
#include "../firmware/atlas_pro/src/line_motion.h"
#include <cassert>
#include <cstdio>
using namespace ridebook;

static bool close(float a,float b,float tolerance=.01f){return fabsf(a-b)<tolerance;}

// Integrate speed independently on the host. Include the two sides of
// each join, the speed ceiling and a timetable too short for the trip.
static void check(const LegSpeed& p){
    assert(std::isfinite(p.duration) && p.duration>0 && p.span>0);
    auto prev=p.at(0);assert(close(prev.metres,0));
    double integrated=0;
    constexpr int steps=8000;
    for(int i=1;i<=steps;++i){
        float t=p.duration*i/steps,dt=t-p.duration*(i-1)/steps;
        auto point=p.at(t);float dv=point.mps-prev.mps;
        assert(point.mps>=0 && point.mps<=100 && point.metres>=prev.metres-.005f);
        assert(dv<=dt*1.001f+.0001f && dv>=-dt*1.101f-.0001f);
        integrated+=.5*(prev.mps+point.mps)*dt;
        if(point.mps>1)assert(close(p.timeTo(point.metres),t,.025f));
        prev=point;
    }
    assert(std::abs(integrated-p.span)<.01+.000002*p.span);
}
static void envelopes(){
    for(float length:{20.f,1000.f,2400.f,25000.f,80000.f})for(float seconds:{30.f,100.f,245.f,500.f,900.f}){
        auto p=LegSpeed::scheduled(length,seconds);check(p);
        assert(p.duration>=seconds-.005f && p.at(0).mps==0 && p.at(p.duration).mps==0);
    }
    assert(LegSpeed::scheduled(0,0).duration==0);
    auto p=LegSpeed::scheduled(10000,500);
    assert(close(p.at(10).metres,27.5f) && close(p.at(10).mps,5.5f));
    assert(close(p.at(490).metres,9965) && close(p.at(490).mps,7));
    for(float v:{0.f,10.f,30.f,70.f})for(float pace:{NAN,5.f,55.f})
        for(float d:{5.f,500.f,3000.f,9000.f})check(p.remaining(d,v,pace));
    for(int i=0;i<500;i+=5){
        auto a=p.at(i);auto r=p.remaining(p.span-a.metres,NAN,NAN);
        assert(close(r.duration,500-i) && close(r.at(0).mps,a.mps));
        assert(close(a.metres+r.at(4).metres,p.at(i+4).metres));
    }
    // Change the lifetime of a measured speed without changing the timetable.
    auto shortMemory=p.remaining(8000,15,NAN,{15,120});
    auto longMemory=p.remaining(8000,15,NAN,{60,120});
    check(shortMemory);check(longMemory);
    assert(shortMemory.at(30).metres>longMemory.at(30).metres);
    assert(close(shortMemory.at(120).mps,longMemory.at(120).mps));
    auto brisk=LegSpeed::scheduled(2306,60);
    assert(brisk.duration>93 && brisk.duration<95);
    auto fast=LegSpeed::scheduled(40000,1200).remaining(1500,100/3.6f,100/3.6f);
    check(fast);
    auto stop=fast.at(fast.duration-100/3.6f/.70f);
    assert(close(stop.mps,100/3.6f) && close(fast.span-stop.metres,551.146f));
}
static void continueLaunch(){
    // A speed fix that agrees with the departure ramp must not delay it.
    // Test a gentle departure and a timetable that needs full acceleration.
    for(auto p:{LegSpeed::scheduled(2500,240),LegSpeed::scheduled(2306,60)}){
        for(float t:{5.f,10.f,15.f}){
            auto fix=p.at(t);
            auto tail=p.remaining(p.span-fix.metres,fix.mps,NAN);
            assert(close(tail.at(0).mps,fix.mps) && close(tail.duration+t,p.duration,.01f));
            for(float dt:{1.f,10.f,60.f}){
                assert(close(tail.at(dt).metres+fix.metres,p.at(t+dt).metres,.02f));
                assert(close(tail.at(dt).mps,p.at(t+dt).mps));
            }
            check(tail);
        }
    }
    // A slower observation keeps its measured speed. A sustained pace
    // provides independent evidence: retain its full effect on the ramps.
    auto p=LegSpeed::scheduled(2500,240);
    auto point=p.at(15);
    auto slow=p.remaining(p.span-point.metres,1,NAN);
    assert(close(slow.at(0).mps,1) && slow.duration>p.duration-15);
    auto paced=p.remaining(p.span-point.metres,point.mps,4);
    assert(paced.first==LegSpeed::Fast && paced.at(10).mps<point.mps);
    check(slow);check(paced);
}
static void calls(int dir){
    // 20 m/s at cruise. The measured train is 1 km from the call.
    constexpr float span=20*(300-10/.55f-10/.70f);
    Anchor sites[]={{1,10000-dir*span,0,0},{2,10000,0,0},{3,10000+dir*span,0,0}};
    uint8_t bytes[]={0,0,0,0,0,0, 1,0,44,1,104,1, 2,0,148,2,148,2};
    RunPlan q{bytes,sites,3,20000};
    constexpr uint32_t tick=UINT32_MAX-9000;
    TunnelAnchor a{{20236,float(10000-dir*1000),dir},tick,0,0,20};
    auto at=[&](uint32_t ms){return forecast(q,a,tick+ms);};
    auto f=at(30000);
    assert(f.ok && f.speed==20 && close(f.chain,10000-dir*400) && f.delay==0);
    assert(q.at({20266,f.chain,dir}).seconds==0);
    // 714.286 m of cruise then 285.714 m of service braking.
    auto brake=at(54286);
    assert(close(brake.speed,7) && close(brake.chain,10000-dir*35));
    assert(!at(64280).platform && at(64290).platform && at(64290).speed==0);
    assert(at(124000).platform && close(at(134286).speed,5.5f));
    // A restart between stations accelerates from rest.
    auto held=a;held.mps=0;
    auto restart=forecastPhase(q,held,tick+5000,0,NAN,0,false,0,nullptr,1,false,true);
    assert(close(restart.speed,2.75f) && close((restart.chain-held.fix.chain)*dir,6.875f));
    // Replace the call and its dwell with an exact passing time.
    bytes[7]=2;bytes[10]=44;
    auto left=q.profile(0),right=q.profile(1);check(left);check(right);
    assert(left.finish>10 && left.finish==right.start);
    a.fix={20000,sites[0].chain,dir};a.station=1;a.mps=0;
    assert(at(299990).next==2 && !at(300000).platform && close(at(300000).chain,10000));
    assert(close(at(299990).speed,at(300010).speed,.03f));
    // A slow fix just before the timing point leaves too little room
    // to reach the planned speed. The ETA must survive the crossing.
    a={{20299,float(10000-dir*5),dir},tick,0,0,2};
    auto before=at(0),after=at(3000);
    assert(before.next==2 && after.next==2 && after.speed<4 && (after.chain-10000)*dir>0);
    assert(before.delay==after.delay && after.delay>5);
}
static void mixedCorridor(){
    // A single published runtime covers two conventional approaches
    // and a long express section. Neither end is a timing point in transit.
    SpeedStrip::Span spans[]={{20000,100,100},{80000,220,220},{100000,100,100}};
    SpeedStrip::Knot knots[10];SpeedStrip track;
    for(bool reverse:{false,true}){
        assert(track.build(reinterpret_cast<const uint8_t*>(spans),3,reverse,knots));
        auto plan=LegSpeed::scheduled(100000,3000,0,0,&track,reverse?-100000:0);
        check(plan);
        auto approach=plan.passage(12000),fast=plan.passage(45000),exit=plan.passage(91000);
        assert(close(plan.duration,3000,.1f) && fast.mps>1.9f*approach.mps);
        assert(close(approach.mps,exit.mps) && fast.mps<220/3.6f);
        // A measured approach speed retires. The train can accelerate
        // to the express profile and return to the approach speed.
        auto tail=plan.remaining(88000,approach.mps,approach.mps);
        check(tail);
        assert(close(tail.passage(33000).mps,fast.mps));
        assert(close(tail.passage(79000).mps,exit.mps));
        assert(close(tail.duration+approach.seconds,3000,.1f));
    }
}
static void restrictions(){
    // A 36 km/h restriction eastbound, 54 westbound. Acceleration starts
    // at its far end. Fit the same timetable using different cruise speeds.
    SpeedStrip::Span spans[]={{4500,120,120},{6500,36,54},{12000,120,120}};
    SpeedStrip::Knot a[10],b[10];LineLimits sheet;
    auto data=reinterpret_cast<const uint8_t*>(spans);
    assert(sheet.forward.build(data,3,false,a) && sheet.back.build(data,3,true,b));
    float goals[2];
    for(int dir:{1,-1}){
        float from=dir>0?0:12000,to=12000-from;
        Anchor stops[]={{1,from,0,0},{2,to,0,0}};
        uint8_t bytes[]={0,0,0,0,0,0,1,0,118,2,118,2};
        RunPlan q{bytes,stops,2,20000};q.limits=&sheet;
        auto leg=q.profile(0);check(leg);goals[dir>0]=leg.goal;
        assert(close(leg.duration,630,.1f));
        float low=dir>0?10:15,begin=dir>0?4500:5500,end=begin+2000;
        auto speed=[&](float x){return leg.at(leg.timeTo(x)).mps;};
        // On this schedule there is slack. The calibrated utilisation
        // applies across both limits and to the transition ramps.
        float use=leg.goal/(120/3.6f),slow=low*use;
        assert(use>0 && use<1 && close(speed(begin),slow) && close(speed(end),slow));
        assert(close(speed(begin-50),use*sqrtf(low*low+70)) && close(speed(end+50),use*sqrtf(low*low+55)));
        assert(close(leg.timeTo(end)-leg.timeTo(begin),2000/slow));
        auto fast=q.profile(0,3);check(fast);
        assert(fast.duration>400 && close(fast.at(fast.timeTo(begin+500)).mps,low));
        float middle=begin+1000,chain=from+dir*middle;
        assert(q.at({20000+uint32_t(lroundf(leg.timeTo(middle))),chain,dir}).seconds==0);
        // A position fix selects a phase. A fresh speed starts another
        // ramp but both obey the same restriction, including inside it.
        for(float x:{500.f,begin-200,begin+500,end+500,11900.f}){
            auto tail=leg.remaining(leg.span-x,NAN,NAN);
            assert(close(leg.timeTo(x)+tail.duration,leg.duration,.05f));
            assert(close(tail.at(5).metres+x,leg.at(leg.timeTo(x)+5).metres,.15f));
        }
        badge::LineMotion motion;motion.observe(1,from+dir*(begin-200),0,dir,25,true,100);
        auto coast=motion.predict(1,30100,12000,&sheet);
        assert(coast.speedKnown && close(coast.speed,low));
        auto old=motion.predict(1,120100,12000,&sheet);
        assert(!old.speedKnown && old.chain==motion.predict(1,240100,12000,&sheet).chain);
        assert(close(LegSpeed::coast(4,45,*sheet.direction(dir),dir*from).metres,180));
        auto tail=leg.remaining(leg.span-begin+200,32,28);check(tail);
        assert(close(tail.at(0).mps,sqrtf(low*low+280)) && close(tail.at(30).mps,slow));
        TunnelAnchor fix{{20200,from+dir*(begin-200),dir},1234,0,0,32};
        auto f=forecast(q,fix,31234,NAN,28);
        assert(f.ok && close(f.speed,slow) && close(f.chain,fix.fix.chain+dir*tail.at(30).metres,.02f));
    }
    assert(goals[1]>goals[0]);
    // The global speed cap clips a long leg's free triangle. A tighter
    // requested time can still change the acceleration at its two ends.
    spans[0]={60000,120,120};
    assert(sheet.forward.build(data,1,false,a));
    auto longRun=LegSpeed::scheduled(60000,1500,0,0,&sheet.forward);check(longRun);
    float v=120/3.6f;
    assert(close(longRun.duration,60000/v+.5f*v*(1/TrainRates::MaxPower+1/TrainRates::MaxBrake),.05f));
    auto feasible=LegSpeed::scheduled(60000,1840,0,0,&sheet.forward);check(feasible);
    assert(close(feasible.duration,1840,.1f));
    // Missing tags leave the ordinary timetable and measured speeds intact.
    spans[0]={12000,0,0};
    assert(sheet.forward.build(data,1,false,a));
    auto free=LegSpeed::scheduled(12000,630);
    auto same=LegSpeed::scheduled(12000,630,0,0,&sheet.forward);
    assert(free.duration==same.duration && free.at(302).metres==same.at(302).metres);
}
int main(){
    envelopes();continueLaunch();calls(1);calls(-1);restrictions();mixedCorridor();
    std::puts("Leg motion: integrals, directed limits, forward and reverse calls and passing speeds agree.");
}
