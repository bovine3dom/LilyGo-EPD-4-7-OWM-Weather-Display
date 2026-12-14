// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/endurance.h"
#include <cassert>
#include <cstdio>
using namespace badge::eco;
static Scene track(){Scene s;s.visible=s.model=s.trusted=true;s.mpp=40;s.mps=24;s.dir=1;s.sigma=25;s.speedSigma=3;s.line=4;return s;}
static void ink(){
    Ink i;auto s=track();s.minute=19;s.minuteIn=49000;assert(!i.due(s));i.stamp(s);assert(i.due(s)==10000);
    s.x=120;assert(i.due(s)==5000);s.y=208;assert(!i.due(s)); // six Euclidean screen pixels, including diagonal motion
    s.x=s.y=0;s.mps=0;assert(i.due(s)==49000);s.minute=20;assert(!i.due(s));s.minute=19;
    s.phaseIn=8100;assert(i.due(s)==8100);s.platform=true;assert(!i.due(s));i.stamp(s);s.visible=false;assert(!i.due(s));
    auto parked=track();parked.mps=0;parked.speedKind=1;parked.kmh=0;parked.speedIn=3001;i.stamp(parked);
    assert(i.due(parked)==3001);parked.speedKind=2;assert(!i.due(parked)); // show when a measured speed expires
    i.stamp(parked);parked.kmh=15;assert(!i.due(parked));
    struct F {bool ok,platform;int next;};
    auto t=phaseDue(2,true,[](uint32_t t){return F{true,t<37111,2};});assert(t>=37111 && t<38111);
    assert(phaseDue(2,false,[](uint32_t){return F{false,false,2};})==Horizon);
    assert(phaseDue(2,false,[](uint32_t t){return F{true,false,t>=11000?3:2};})<12000);
}
static void opportunities(){
    Policy p;auto s=track();assert(!p.plan(700,s).gps);p.observe(1000,10,4,0,false);
    auto dry=p.plan(101000,s);s.chain=12000;s.tunnel={1000,32000,true};auto sheltered=p.plan(101000,s);
    assert(sheltered.why==Bore && sheltered.gps>dry.gps && sheltered.gps<=200000);
    assert(!p.plan(301000,s).gps);s.dir=-1;s.chain=1400;assert(shelter(s,25)<8000);s.chain=1050;assert(!shelter(s,25));
    s.chain=12000;s.trusted=false;assert(!shelter(s,25));s.trusted=true;s.tunnel.bore=false;assert(!shelter(s,25));
    s.tunnel.bore=true;s.dir=1;assert(!shelter(s,20000));s.sigma=450;
    p.observe(145000,12,4,11700,false);assert(p.plan(170000,s).gps==0); // direct fixes inside a mapped bore outrank its label
    p.observe(171000,12,4,900,true);assert(p.plan(185000,s).gps==0); // high innovation calls for more information even here
    s.tunnel.bore=false;s.sigma=10;s.station=true;p.observe(300000,12,4,900,false);
    assert(p.plan(321500,s).gps<=500);s.station=false;s.phaseIn=14000;assert(p.plan(322001,s).gps==0);
    Policy wrap;wrap.observe(UINT32_MAX-4000,10,4,20,false);s.phaseIn=Horizon;s.model=s.trusted=false;
    assert(wrap.plan(6000,s).gps>0 && !wrap.plan(50000,s).gps);
}
static void bootstrap(){
    Scene s=track();s.model=s.trusted=false;s.mps=13;Policy p;p.begin(1000);
    for(unsigned t=21000;t<=54000;t+=1000){
        p.observe(t,12,4,float(t)*.013f,false);if(t<53000)assert(p.outcome(t,s)==Policy::Listening);}
    assert(p.outcome(54000,s)==Policy::Useful && p.leadMs==20000);
    Policy phone;phone.begin(2000);phone.observe(9000,10,4,50,false,false);
    assert(phone.measured && !phone.got && !phone.leadMs && !phone.attemptFixes);
    assert(phone.outcome(10000,s)==Policy::Listening && phone.outcome(10000,track())==Policy::Useful);
    Policy warm;warm.begin(1000,false);warm.observe(21000,12,4,50,false);
    assert(!warm.leadMs);auto a=track();warm.observe(54000,12,4,60,false);
    assert(p.plan(84000,a).gps+20000==warm.plan(84000,a).gps);
}
static void windows(){
    Policy p;auto s=track();p.begin(100);assert(p.outcome(100000,s)==Policy::Listening);
    assert(p.outcome(120100,s)==Policy::Miss);s.goodSky=true;assert(p.outcome(120100,s)==Policy::Listening);
    assert(p.outcome(150100,s)==Policy::Miss);p.finish(150100,Policy::Miss,s);assert(p.plan(150100,s).gps==30000 && !p.plan(180100,s).gps);
    for(int j=0;j<5;++j)p.finish(200000,Policy::Miss,s);
    assert(p.plan(200000,s).gps==240000);
    Policy probe;auto in=track();in.chain=3000;in.tunnel={0,18000,true};in.weakSky=true;probe.begin(0);
    assert(probe.outcome(24999,in)==Policy::Miss);in.weakSky=false;assert(probe.outcome(24999,in)==Policy::Listening);
    probe.finish(25000,Policy::Miss,in);in.tunnel.bore=false;assert(probe.plan(26000,in).gps==29000);
    in.open=true;assert(!probe.plan(26000,in).gps); // clear-sky opportunity after a mapped bore
    p.begin(500000);p.observe(501000,NAN,4,12,false);assert(!p.got);
    p.observe(502000,125,4,12,false);
    assert(p.got && p.measured && p.fixSigma==125 && p.outcome(502000,s)==Policy::Listening);
    Policy broad;broad.begin(0);
    for(unsigned t=6000;t<=10000;t+=1000)broad.observe(t,125,4,12,false);
    assert(broad.outcome(10000,s)==Policy::Listening);
    for(unsigned t=11000;t<=13000;t+=1000)broad.observe(t,25,4,12,false);
    assert(broad.outcome(13000,s)==Policy::Useful);
    for(unsigned t:{502000u,502000u,508000u,509000u,510000u})p.observe(t,12,4,12,false);
    assert(p.attemptFixes==4 && p.outcome(510000,s)==Policy::Useful);s.platform=true;assert(p.outcome(510000,s)==Policy::Listening);
    for(unsigned t=524000;t<=544000;t+=1000)p.observe(t,10,4,12,false);
    assert(p.outcome(544000,s)==Policy::Useful);p.finish(544000,Policy::Useful,s);assert(!p.misses && p.plan(544000,s).gps>=12000);
}
static void weakReception(){
    Scene weak=track();weak.weakSky=true;weak.trusted=false;
    Policy p;p.begin(0);
    for(unsigned t=0;t<120000;t+=1000)assert(p.outcome(t,weak)==Policy::Listening);
    p.finish(120000,Policy::Miss,weak);
    p.begin(150000);
    for(unsigned t=150000;t<174000;t+=1000)assert(p.outcome(t,weak)==Policy::Listening);
    assert(p.outcome(174000,weak)==Policy::Miss);
    // A missing report, a promising sky or a long gap breaks the weak sequence.
    for(unsigned mode=0;mode<3;++mode){
        p.begin(0);
        for(unsigned t=0;t<=21000;t+=1000)assert(p.outcome(t,weak)==Policy::Listening);
        Scene other=weak;other.weakSky=false;other.goodSky=mode==1;
        if(mode<2)assert(p.outcome(23000,other)==Policy::Listening);
        assert(p.outcome(25000,weak)==Policy::Listening);
        assert(p.outcome(48000,weak)==Policy::Listening);
    }
    // Keep listening across the imminent exit of a trusted bore.
    auto exit=weak;exit.trusted=true;exit.chain=5950;exit.tunnel={0,6000,true};
    p.begin(0);
    for(unsigned t=0;t<=30000;t+=1000)assert(p.outcome(t,exit)==Policy::Listening);
    // Constant weak reception. Clock and ink wakes cost zero here. Contrast
    // missing RF data, for which the normal cold-start allowance still applies.
    auto radio=[](Scene s){
        Policy q;unsigned on=0;
        for(unsigned t=0;t<3600000;t+=1000){
            if(q.attempt){
                auto r=q.outcome(t,s);if(r!=Policy::Listening)q.finish(t,r,s);
            }
            if(!q.attempt && !q.plan(t,s).gps)q.begin(t);
            on+=q.attempt;
        }
        return on;
    };
    unsigned probe=radio(weak);weak.weakSky=false;unsigned full=radio(weak);
    assert(full>=1200 && probe<500);
    std::printf("Synthetic hour without fixes: %u receiver seconds with full windows, %u with sustained weak reports.\n",full,probe);
}
// Exercise the planner for eight synthetic hours. Advance the CPU straight to the next deadline while the rail is off.
static void day(){
    Policy p;unsigned windows=0,miss=0,good=0,inks=0,drawOnly=0,inside=0,offSecs=0,clockOnly=0,recovered=0;bool awaiting=false;
    unsigned moved=0,fromSleep=0,shared=0,motionOnly=0;
    for(unsigned t=0;t<28800;){unsigned hour=t/3600,j=t%3600;bool station=j>=2400 && j<2580,bore=j>=600 && j<1200;
        bool napped=t && !p.attempt; // a window that ends on this tick was already awake
        auto s=track();s.platform=station;s.mps=station?0:24;s.chain=24.f*(hour*3420+j-int(std::clamp(int(j)-2400,0,180)));
        s.x=s.chain;s.call=hour*2+(j>=2400);s.tunnel={24.f*(hour*3420+600),24.f*(hour*3420+1200),bore};
        unsigned now=t*1000;s.goodSky=s.open=!bore;s.weakSky=bore;s.minute=t/60;s.minuteIn=(60-t%60)*1000;
        s.phaseIn=(j<2400?2400-j:station?2580-j:3600-j)*1000;s.sigma=p.measured?std::hypot(10.f,(now-p.fixAt)*.0025f):500;
        if(j>=600 && j<1200)awaiting=true;
        if(p.attempt){if(!bore && now-p.began>=5000){p.observe(now,12,4,s.chain,false);if(awaiting){++recovered;awaiting=false;}}
            auto r=p.outcome(now,s);if(r!=Policy::Listening){good+=r==Policy::Useful;miss+=r==Policy::Miss;p.finish(now,r,s);}}
        auto a=p.plan(now,s);if(!a.ink){
            ++inks;if(!p.attempt && a.gps)++drawOnly;if(station)++clockOnly;
            if(p.ink.set && std::hypot(s.x-p.ink.last.x,s.y-p.ink.last.y)>=PixelStep*s.mpp){
                ++moved;
                if(napped){
                    ++fromSleep;
                    // Would the same tick still need GPS or new ink with the marker held still?
                    auto held=s;held.x=p.ink.last.x;held.y=p.ink.last.y;
                    if(!a.gps || !p.ink.due(held))++shared;else ++motionOnly;
                }
            }
            p.ink.stamp(s);a=p.plan(now,s);
        }
        if(!a.gps && !p.attempt){++windows;inside+=bore;p.begin(now);}
        if(p.attempt){++t;continue;}
        unsigned dt=std::max(1u,std::min(a.gps,a.ink)/1000);dt=std::min(dt,28800-t);offSecs+=dt;t+=dt;
    }
    assert(recovered==8 && good>100 && miss>=8 && inside>0 && inside<windows/5 && offSecs>20000 && drawOnly>800 && clockOnly>8);
    assert(motionOnly && shared && motionOnly+shared==fromSleep && fromSleep<=moved && moved<=inks);
    std::printf("Six pixels: %u crossings, %u from sleep (%u motion alone, %u shared), %u already awake.\n",moved,fromSleep,motionOnly,shared,moved-fromSleep);
    std::printf("Synthetic 8 h: %u GPS windows (%u useful, %u timeout), %u starts inside bores, %u/8 exits reacquired; %u receiver-off seconds, %u ink deadlines (%u radio-off).\n",windows,good,miss,inside,recovered,offSecs,inks,drawOnly);
}
int main(){ink();opportunities();bootstrap();windows();weakReception();day();}
