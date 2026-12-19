// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/assist_value.h"
#include <cassert>
using namespace badge;
using namespace badge::phone;
static void innovation(){
    Prediction p;p.add(-200,0,.5);p.add(200,0,.5);p.finish();
    assert(p.surprise(200,0,10,NAN)<.02f);
    assert(p.surprise(0,200,10,NAN)>.95f);
    assert(p.surprise(0,200,300,NAN)<.01f);
    assert(p.surprise(0,200,300,NAN)>0);
    p.speed=22;p.velocitySigma=1;
    assert(p.surprise(0,0,10,0)>.98f);
    p.velocitySigma=24;
    assert(p.surprise(0,0,10,0)<.01f);
    Prediction separate[2];separate[0].add(-200,0,.5);separate[1].add(200,0,.5);
    Prediction copy[2]={separate[0],separate[1]};
    assert(Prediction::disagreement(separate,2,0,0,10)>.95f);
    assert(Prediction::disagreement(copy,2,200,0,10)<.2f);
    auto r=p.risk();
    assert(fabsf(r.metres()-200/sqrtf(3.14159265f))<1);
    assert(r.after(20)<r.after(200) && r.after(200)<r.metres());
    eco::Policy s;uint32_t t=UINT32_MAX-9000;
    s.observe(t,10,0,0,.99f);
    assert(s.surprising(t+20000) && !s.surprising(t+180000));
    s.note(t-2000,.01f);assert(s.surpriseLevel(t)>.98f);
    s.note(t+20000,.01f);assert(!s.surprising(t+20000));
}
static void opportunities(){
    Requests p;eco::Scene s;s.visible=s.model=s.trusted=s.goodSky=true;
    s.sigma=22;s.mps=20;s.dir=1;s.chain=1000;
    Prediction a;a.add(-22,0,.5f);a.add(22,0,.5f);a.finish();
    uint32_t t=UINT32_MAX-160000;
    auto decide=[&](uint32_t ms,float shock=0){return p.decide(t+ms,ms,s,a,shock);};
    assert(decide(1000).action==Decision::Wait);
    assert(decide(103000).action==Decision::Wait);
    // A precise-looking but contradicted train should prompt a search.
    assert(decide(103000,.8f).action==Decision::Search);
    s.phaseIn=90000;
    auto approach=decide(103000);
    assert(approach.action==Decision::Check && approach.cheap>approach.gps);
    assert(decide(103000,.8f).action==Decision::Search);
    s.phaseIn=eco::Horizon;
    float plain=decide(103000).cheap;
    assert(plain<approach.cheap);
    a.ambiguity=.5f;
    assert(decide(103000).cheap>plain);
    s.sigma=350;
    // Age grants an opportunity. The actual law above is narrow, so a
    // broad schedule alone cannot force a full search.
    auto due=decide(61000);
    assert(due.gps<0 && due.action!=Decision::Search);
    s.sigma=22;
    s.platform=true;a.waiting=.95f;
    p.start(Locate,t);p.result(Locate,t+10000,true,true);
    assert(decide(180000).action==Decision::Wait);
    assert(decide(190000).action==Decision::Check);
    p.start(CheckCache,t+190000);p.result(CheckCache,t+196000,true,false,2);
    assert(p.gps.remaining(t+196000)==414000);
    assert(decide(196000).action==Decision::Wait);
    assert(p.checkWait(t+196000)==2*p.model.checkInterval);
    auto copy=p;copy.start(Locate,t+610000);copy.result(Locate,t+625000,true,true);
    assert(copy.checkWait(t+805000)>0 && copy.gps.remaining(t+805000)==420000);
    assert(decide(599000).action==Decision::Wait);
    assert(decide(610000).action==Decision::Search);
    p.start(CheckCache,t+700000);p.result(CheckCache,t+704000,true,false,0);
    assert(p.checkWait(t+900000)>3000000 && !p.gps.remaining(t+900000));
    // With no new evidence the whole budget does not get stuck in a bore.
    s.goodSky=s.platform=false;s.tunnel={0,18000,true};a.ambiguity=0;
    assert(decide(910000).action==Decision::Wait);
    s.chain=17950;
    assert(decide(910000).action==Decision::Search);
    Requests b;
    auto old=b.fixes.mean(.8f);b.start(Locate,20);b.result(Locate,40,true,false,0,NoFix);
    assert(b.fixes.mean(.8f)<old && b.gps.remaining(50)==599990);
    b.start(CheckCache,200000);b.result(CheckCache,210000,false,false);
    assert(b.gps.remaining(210000)==390040 && b.checkWait(210000)>180000);
    b.model.gpsCost=5000;
    assert(b.decide(600040,0,s,a,0,true).action!=Decision::Search);
    b.model.gpsCost=50;
    assert(b.decide(600040,0,s,Prediction{},0,true).action==Decision::Search);
}
static void scheduling(){
    for(float gps:{-8.f,0.f,4.f,20.f})for(float cheap:{-4.f,0.f,4.f,30.f})
        for(unsigned radio:{0u,1u})for(unsigned cache:{0u,1u}){
            Decision d;d.gps=gps;d.cheap=cheap;d.gpsWait=radio;d.cheapWait=cache;d.choose();
            float best=std::max({0.f,radio?0.f:gps,cache?0.f:cheap});
            assert(d.action==Decision::Search?(!radio && gps==best && gps>0):
                   d.action==Decision::Check?(!cache && cheap==best && cheap>0):best==0);
        }
    Requests p;
    for(auto reason:{None,Budget,LowBattery,GPSOff,Fault,Cached}){
        p.start(Locate,100);p.result(Locate,150,true,true,0,reason);
        assert(p.fixes.total==0 && p.gps.remaining(150)==600000 && p.failures==0);
    }
    p.result(Locate,200,true,false,0,Acquired);
    assert(p.fixes.total==1 && p.fixes.yes==1);
    p.result(Locate,220,true,true,0,TooOld);
    assert(p.fixes.total>1 && p.fixes.yes<1);
    p.result(Locate,240,false,false,0,NoFix);
    assert(p.fixes.total<2 && p.failures==1);
}
int main(){innovation();opportunities();scheduling();}
