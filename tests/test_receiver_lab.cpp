// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/gnss_probe.h"
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
using namespace badge;
using B=std::vector<uint8_t>;
static B packet(unsigned c,unsigned id,B p){B b={0xba,0xce,uint8_t(p.size()),uint8_t(p.size()>>8),uint8_t(c),uint8_t(id)};b.insert(b.end(),p.begin(),p.end());uint32_t s=0;
    for(unsigned i=2;i<b.size();++i)s+=uint32_t(b[i])<<(8*((i-2)%4));
    for(int j=0;j<4;j++)b.push_back(uint8_t(s>>(8*j)));
    return b;}
struct Rig {
    ReceiverLab l;ReceiverProbe rx;uint32_t now=0,tod=86360000;std::map<int,int> rates{{0x4e03,1},{0x120,0},{0x310,0},{0x311,0}};
    int writes=0,emit=0;bool shortTable=false,deny=false,skew=false;uint32_t saved=0;std::vector<std::string> events;static inline Rig* self=nullptr;
    Rig(){self=this;ReceiverProbe::lab=&l;for(int i=0;i<34;i++)rates[0x200+i]=i%3;attach();}
    void attach(){l.event=[](const ReceiverLab&,const char* e){self->events.emplace_back(e);};l.cookie=[](uint32_t s){if(self->deny)return false;self->saved=s;return true;};l.data=[](uint32_t,uint32_t,CasicSample::Part,const uint8_t*,unsigned){++self->emit;};}
    void feed(B b){for(auto x:b)assert(rx.byte(x,now));}
    void frame(unsigned c,unsigned id,B p){feed(packet(c,id,p));}
    void sol(unsigned id){B p(id==2?72:id==17?64:20);uint32_t t=now-now%1000+(id==17 && skew?1000:0);memcpy(p.data(),&t,4);
        if(id==2){p[4]=7;p[8]=5;}else if(id==17){p[31]=7;}else{p[4]=1;p[5]=0;p[6]=id==0x22?2:0;p[10]=0xc0;p[11]=1;}
        frame(1,id,p);}
    void send(const uint8_t* b,size_t n){assert(b[4]==6 && b[5]==1);B payload(b+6,b+n-4);assert(B(b,b+n)==packet(6,1,payload));
        if(n==10){for(auto i=rates.rbegin();i!=rates.rend();i++){if(shortTable && i==rates.rbegin())continue;frame(6,1,{uint8_t(i->first>>8),uint8_t(i->first),uint8_t(i->second),0});}}
        else{auto rate=int(b[8]|b[9]<<8);if(rate==65535){if(b[6]==1)sol(b[7]);}else{int k=b[6]*256+b[7];assert(rates.count(k));rates[k]=rate;++writes;}}
        frame(5,1,{6,1,0,0});}
    void run(unsigned duration,bool usb=true,bool fixes=true,bool duplicates=false,bool field=false){while(duration>=100){duration-=100;now+=100;
        if(now%1000==0){if(!duplicates)tod=(tod+1000)%86400000;l.gga(fixes);if(fixes)l.fix(now,tod);if(rates[0x120])sol(0x20);}
        l.tick(now,usb,[&](auto b,auto n){send(b,n);},field);}}
    bool saw(const char* v)const{return std::find(events.begin(),events.end(),v)!=events.end();}
};
int main(){
    {Rig r;auto original=r.rates;r.run(180000,true,false);assert(!r.writes && !r.l.complete() && r.saw("same-tick"));r.run(10000,true,true,true);assert(!r.writes);
        r.run(17500);assert(r.saved && !r.l.complete());r.run(50000);assert(r.l.complete() && r.saw("fixed-test-restored") && !r.saved && r.rates==original && !r.l.ranges());}
    {Rig r;auto original=r.rates;r.skew=true;r.run(90000,false);assert(!r.writes && !r.saw("same-tick"));r.shortTable=true;r.run(70000);assert(!r.writes);r.shortTable=false;r.deny=true;r.run(180000);assert(!r.writes && r.rates==original);}
    {Rig r;auto original=r.rates;r.run(14000);assert(r.saved);r.run(40000,true,false);assert(r.saw("partial-test-restored") && !r.l.complete() && r.rates==original && !r.saved);r.run(160000);assert(r.l.complete() && r.l.count()==2);}
    {Rig r;auto original=r.rates;r.run(14000);assert(r.saved);r.run(20000,false);assert(!r.saved && r.saw("recovered") && r.rates==original && !r.l.complete());}
    {Rig r;auto original=r.rates;r.run(14000);assert(r.saved);r.l={};r.attach();r.rx.reset();r.l.resetPending(r.saved);r.run(20000,false,false);assert(r.saw("recovered") && !r.saved && r.rates==original);}
    {Rig r;auto original=r.rates;r.run(65000,false,true,false,true);assert(r.saw("fixed-test-restored") && r.rates==original);
        for(unsigned i=0;i<3;i++)assert(r.l.windowGga[i]>=2 && r.l.windowGga[i]==r.l.windowFixed[i]);}
    {Rig r;B p(80);p[11]=2;p[46]=1;double v=20230004.5;memcpy(p.data()+16,&v,8);r.frame(3,0x10,p);assert(r.l.ranges()==1 && r.l.validRanges()==1 && r.emit==1);
        auto bad=packet(3,0x10,p);bad.back()^=4;r.feed(bad);assert(r.l.ranges()==1 && r.l.checksumErrors==1);
        r.feed({0xba,0xce,0xfc,0xff,3,0x10});assert(r.l.badSizes==1);r.feed({0xba,0xce,80});r.now+=701;r.frame(3,0x11,B(16));assert(r.l.partialFrames==1 && r.l.positions()==1);}
    puts("Receiver lab: validated UART, matched receiver ticks, gated fix, full rate readback, retry, unplug and restart passed.");
}
