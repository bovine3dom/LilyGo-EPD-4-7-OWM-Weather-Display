// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/tunnel_forecast.hpp"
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
    auto brisk=LegSpeed::scheduled(2306,60);
    assert(brisk.duration>93 && brisk.duration<95);
    auto fast=LegSpeed::scheduled(40000,1200).remaining(1500,100/3.6f,100/3.6f);
    check(fast);
    auto stop=fast.at(fast.duration-100/3.6f/.70f);
    assert(close(stop.mps,100/3.6f) && close(fast.span-stop.metres,551.146f));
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
int main(){envelopes();calls(1);calls(-1);std::puts("Leg motion: integrals, service limits, forward and reverse calls and passing speeds agree.");}
