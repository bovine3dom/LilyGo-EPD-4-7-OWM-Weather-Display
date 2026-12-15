// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_assist.h"
#include "phone_forecast.h"
#include "ride_flight.h"
#include "../../../tools/ridebook/phone_orbits.hpp"
#include <atomic>

namespace badge::phone {
struct SignalFrame {
    uint32_t at;
    uint8_t bytes[20];
    static bool valid(Request req,const uint8_t* p,unsigned n){
        if(!req.raw || req.kind!=Locate || n<5 || u32(p+1)!=req.id || *p<0x20 || *p>0x2b)return false;
        if(*p>=0x2a)return req.history && n==(*p==0x2a?15:18);
        constexpr uint8_t sizes[]={20,20,20,14,20,8,20,15,20,5};
        return n==sizes[*p-0x20] && (*p<0x27 || req.orbits);
    }
};
// A cached GPS sample travels separately from the reply clock, even
// during an orbit or power pause. Only adjacent, complete parts count.
struct Historical {
    Reply fix;
    bool waiting=false;
    bool take(const SignalFrame& frame){
        auto p=frame.bytes;
        bool second=waiting && *p==0x2b;
        waiting=false;
        if(second)return fix.coordinates(p,true);
        if(*p!=0x2a || !PcfClock::valid(u32(p+5)) || u16(p+9)>=1000)return false;
        fix={};fix.at=frame.at;fix.age=u32(p+11);
        fix.utcMs=1000LL*u32(p+5)+u16(p+9)+fix.age;
        waiting=true;return false;
    }
};
// One Bluedroid producer, one application consumer. Write replies retain
// their own channel, even if a long tile read fills this queue.
class SignalQueue {
    static constexpr unsigned Limit=128;
    std::atomic<unsigned> head{0},tail{0};
    SignalFrame frames[Limit];
public:
    std::atomic<unsigned> losses{0};
    ForecastInbox forecast;
    void reset(){head=tail=losses=0;forecast.reset();}
    void push(const uint8_t* p,unsigned n,uint32_t now){
        auto t=tail.load();
        // A missing fragment invalidates the rest of the stream. Retain the
        // final position channel and report the loss on the serial log.
        if(losses.load() || t-head.load()==Limit){++losses;return;}
        auto& f=frames[t%Limit];
        f.at=now;memset(f.bytes,0,sizeof f.bytes);memcpy(f.bytes,p,n);tail=t+1;
    }
    bool pop(SignalFrame& f){
        auto h=head.load();
        if(tail.load()==h)return false;
        f=frames[h%Limit];head=h+1;return true;
    }
};

struct Sky {
    struct Ray {uint8_t az,el,cn;};
    Ray rays[128];
    unsigned n=0,seen=0,good=0,gl=0;
    uint32_t at=0;
};

struct SignalStream {
    using Epoch=ridebook::pixel::Epoch;
    using Orbits=ridebook::pixel::Orbits;
    Orbits nav;
    Epoch epoch;
    Sky sky;
    uint8_t block[40];
    unsigned part=0,sv=0,remain=0,needed=0;
    uint32_t lastCollect=0;
    bool refreshed=false;
    uint32_t recent=0;
    bool due(uint32_t now,int64_t utcMs)const{
        if(refreshed && now-lastCollect<3600000)return false;
        if(nav.ready(utcMs,3600)<4)return true;
        auto gps=(utcMs-ridebook::pixel::EpochMs)/1000+18+3600;
        for(unsigned i=0;i<32;++i)if((recent>>i)&1)
            if(!nav.channels[i].active.valid(gps/604800,gps%604800))return true;
        return false;
    }
    void begin(){part=remain=needed=recent=0;}
    enum Event {None,Broadcast,Orbit,Codes,Survey,Extended};
    // Save each complete transport group, including an isolated subframe.
    // The original broadcast survives cache expiry and a change of issue.
    FlightRow broadcast(const SignalFrame& end,uint32_t boot,uint32_t id,Event event)const{
        FlightRow r;
        r.boot=boot;r.ms=end.at;r.tod=id;r.kind=20;r.flags=event==Orbit;
        r.listed=sv;r.sigma=end.bytes[18];r.groups=end.bytes[19];
        static_assert(offsetof(FlightRow,date)==20 && offsetof(FlightRow,candidates)==20+sizeof block);
        memcpy(reinterpret_cast<uint8_t*>(&r)+offsetof(FlightRow,date),block,sizeof block);
        return r;
    }
    static float error(unsigned x){return exp2f(x*.125f)-1;}
    Event take(const SignalFrame& f){
        auto p=f.bytes;unsigned op=p[0],x=p[5];
        if(op!=0x24)remain=0;
        if(op!=0x26)needed=0;
        if(op!=0x21 && op!=0x22)part=0;
        switch(op){
        case 0x20:
            sv=x;part=1;memcpy(block,p+6,14);break;
        case 0x21:
            if(x!=sv || part!=1){part=0;break;}
            part=2;memcpy(block+14,p+6,14);break;
        case 0x22:{
            bool ok=x==sv && part==2;part=0;if(!ok)break;
            memcpy(block+28,p+6,12);
            return nav.receive(x,p[18],p[19],block,f.at)?Orbit:Broadcast;
        }
        case 0x23:
            if(!x || x>Epoch::Limit || !PcfClock::valid(u32(p+8)) || u16(p+12)>=1000)break;
            epoch.at=f.at-u16(p+6);epoch.utcMs=1000LL*u32(p+8)+u16(p+12);
            epoch.n=0;remain=x;break;
        case 0x24:{
            if(!remain || !x || x>32){remain=0;break;}
            auto& m=epoch.rows[epoch.n++];
            m.sv=x;m.txNs=0;recent|=1u<<(x-1);
            for(unsigned i=0;i<7;++i)m.txNs|=int64_t(p[6+i])<<(8*i);
            uint32_t bits=uint32_t(u16(p+13))<<16;
            memcpy(&m.offsetNs,&bits,4);
            m.uncertaintyNs=error(p[15]);m.cn=p[16];
            m.rate=int16_t(u16(p+17))*.1f;m.rateSigma=.01f*error(p[19]);
            if(!--remain)return Codes;
            break;
        }
        case 0x25:
            if(x>128)break;
            sky.at=f.at-u16(p+6);sky.n=sky.good=sky.gl=sky.seen=0;needed=x;
            if(!needed)return Survey;
            break;
        case 0x26:
            for(unsigned i=5;i<20 && needed;i+=3){
                auto& r=sky.rays[sky.n++];
                r={p[i],p[i+1],uint8_t(p[i+2]&127)};
                sky.seen+=r.cn>0;sky.good+=r.cn>=25;sky.gl+=r.cn && (p[i+2]&128);
                if(!--needed)return Survey;
            }
            break;
        case 0x29:
            refreshed=true;lastCollect=f.at;return Extended;
        }
        return None;
    }
};
}
