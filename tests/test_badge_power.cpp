// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/common/h752_charge.h"
#include "../firmware/atlas_pro/src/refresh_budget.h"
#include "../firmware/atlas_pro/src/boot_tap.h"
#include "../firmware/atlas_pro/src/power_trace.h"
#include <cassert>
#include <cstring>

using namespace h752;
void word(int reg,unsigned value){ Wire.gauge[reg]=value&255;Wire.gauge[reg+1]=(value>>8)&255; }
void sourceWords(){
    Wire={};Wire.charger[20]=6;Wire.charger[11]=0;Wire.charger[3]=16;
    word(0x0a,8);word(0x0c,uint16_t(-93));word(0x14,uint16_t(-97));word(0x2c,47);
    word(0x10,820);word(0x12,1800);word(0x16,520);word(0x18,65535);
    const auto c=Wire.charger,g=Wire.gauge;
    auto s=powerReading(sample());assert(s.valid && !s.input && s.soc==47 && s.net==-93 && s.average==-97);
    assert(s.clock.remaining==820 && s.clock.capacity==1800 && s.clock.empty==520 && s.clock.full==65535);
    assert(c==Wire.charger && g==Wire.gauge);
    Wire.missing=true;assert(!powerReading(sample()).valid);
}
void shutdownGuard(){
    Wire={};Wire.charger[20]=0x46;Wire.charger[3]=16;Wire.charger[9]=0x4c;
    word(0x0a,8);word(0x08,3940);word(0x0c,uint16_t(-97));
    auto clean=Wire;assert(supply(sample())==Supply::Battery);
    auto blocked=[&](Supply expected){auto c=Wire.charger,g=Wire.gauge;
        assert(supply(sample())==expected && !switchOffBattery() && c==Wire.charger && g==Wire.gauge);Wire=clean;};
    Wire.charger[11]=4;blocked(Supply::Usb);Wire.charger[17]=128;blocked(Supply::Usb);
    Wire.charger[11]=2<<5;blocked(Supply::Usb);Wire.charger[3]|=32;blocked(Supply::Unknown);
    word(0x0a,0);blocked(Supply::Unknown);word(0x0c,24);blocked(Supply::Unknown);
    Wire.missing=true;blocked(Supply::Unknown);Wire.charger[20]=0xff;blocked(Supply::Unknown);
    assert(switchOffBattery());clean.charger[9]|=32;assert(Wire.charger==clean.charger && Wire.gauge==clean.gauge);
}
void timing(){
    BatteryClock c;PowerReading s{true,24,378,370,true,true,false,{65535,131,422,1720}};
    assert(c.update(s,100).minutes<0);auto b=c.update(s,5100);assert(b.flow==Flow::Fill && b.minutes==131 && !b.approximate);
    char str[37];footer(str,112,s.soc,b,false);assert(!strcmp(str,"112 km/h  24%  \x7f 2h10"));
    s.input=s.charging=false;s.net=-145;s.clock={245,65535,595,1720};
    assert(c.update(s,6000).minutes<0);assert(c.update(s,12000).minutes<0); // stale positive average
    s.average=-148;b=c.update(s,12200);assert(b.flow==Flow::Drain && b.minutes==245);
    footer(str,-1,48,b,false);assert(!strcmp(str,"-- km/h  48%  4h05 left"));
    s.clock.empty=65535;assert(c.update(s,16000).minutes<0);
    b=c.update(s,40000);assert(b.approximate && b.minutes==241);footer(str,75,47,b,false);assert(strstr(str,"~4h00 left"));
    s.clock.remaining=2000;assert(c.update(s,41000).minutes<0);
    s.input=true;s.charging=true;assert(c.update(s,42000).flow==Flow::Drain);
    s.net=40;s.average=42;s.clock.full=65535;c.update(s,43000);assert(c.update(s,80000).minutes<0);
    s.net=0;s.charging=false;s.done=true;s.soc=100;b=c.update(s,81000);assert(b.flow==Flow::Full && b.minutes==0);
    s.valid=false;assert(c.update(s,82000).flow==Flow::Unknown);
    footer(str,0,100,b,true);assert(!strcmp(str,"Asleep  100%"));
    for(auto flow:{Flow::Unknown,Flow::Full,Flow::Fill,Flow::Drain})for(int m:{-1,0,59,61,1439,65534}){
        footer(str,999,100,{flow,m,false},false);assert(strlen(str)<=36 && !strstr(str,"Awake") && !strstr(str,"to full"));
        assert(bool(strchr(str,h752::ChargeGlyph))==(flow==Flow::Fill));
    }
}
void refreshes(){
    badge::RefreshBudget r;r.reset(0);
    for(unsigned t=0;t<600000;t+=40)assert(!r.due(t,t/30000));
    assert(r.due(600000,20)); // twelve real pages and ten minutes
    r.reset(0);assert(!r.due(0,4));for(unsigned t=40;t<1200000;t+=40)assert(!r.due(t,4));
    assert(r.due(1200000,4)); // a busy marker on one page
    r.reset(0);assert(!r.due(0,4));assert(!r.due(3600000,4));assert(!r.due(7200000,4));
    r.reset(0);for(int i=0;i<12;++i)assert(!r.due(i*1000,i));
    assert(!r.due(600100,11));assert(r.due(601100,12)); // wait for a pan instead of a status edit
    uint32_t start=0xfffff000;r.reset(start);
    for(int i=0;i<=12;++i)assert(r.due(start+i*50000,i)==(i==12));
    badge::BootTap b;b.begin(true,0);
    assert(!b.sample(false,200) && !b.sample(false,240)); // release after wake
    assert(!b.sample(true,250) && !b.sample(false,259) && !b.sample(false,300)); // contact bounce
    assert(!b.sample(true,320) && !b.sample(true,345) && !b.sample(false,385) && b.sample(false,410));
    assert(!b.sample(false,440));
}
void trace(){
    badge::Bench b;b.arm(100);b.update(500,false,true,true);assert(b.phase==b.Armed);
    b.update(600,true,false,true);assert(b.phase==b.On1);b.update(90600,true,false,true);assert(b.phase==b.Off);
    b.update(180600,true,false,true);assert(b.phase==b.On2);b.update(270600,true,false,true);assert(b.phase==b.Idle);
    b.arm(300000);b.update(420000,true,false,true);assert(b.phase==b.Idle);
    b.arm(500000);b.update(500001,true,false,true);b.update(590001,true,false,true);
    b.update(590010,false,true,true);assert(b.phase==b.Idle);
    b.arm(600000);b.update(600002,true,false,false);assert(b.phase==b.Idle);
    badge::PowerTrace<3> t;badge::PowerPoint p{};for(unsigned i=0;i<5;++i){p.ms=i;t.add(p);}
    unsigned i=2;t.each([&](auto v){assert(v.ms==i++);});assert(i==5);
    char text[37];footer(text,95,64,{Flow::Drain,120,false},false,true);
    assert(!strcmp(text,"~95 km/h  64%  2h00 left"));
}
int main(){sourceWords();shutdownGuard();timing();refreshes();trace();}
