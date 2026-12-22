// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_assist.h"
#include "phone_forecast.h"
#include "phone_survey.h"
#include "phone_rolling.h"
#include "../../../tools/ridebook/phone_orbits.hpp"
#include <atomic>

namespace badge::phone {
struct SignalFrame {
    uint32_t at;
    uint8_t bytes[20];
    static bool valid(Request req,const uint8_t* p,unsigned n){
        if(n<5 || u32(p+1)!=req.id || *p<0x20 || *p>0x2b)return false;
        if(req.kind==CheckCache){if(*p<0x28)return false;}
        else if(!req.raw || req.kind!=Locate)return false;
        if(*p>=0x2a)return req.history && (*p==0x2a?(n==15 || n==17):n==18);
        if(*p>=0x28)return req.history && req.network && (*p==0x28?(n==20 && p[19]<=1):n==18);
        if(*p==0x27)return req.adaptive() && n==16 && u32(p+6)<=INT32_MAX;
        constexpr uint8_t sizes[]={20,20,20,14,20,8,20};
        return *p<=0x26 && n==sizes[*p-0x20];
    }
};
// A cached GPS sample travels separately from the reply clock, even
// during an orbit or power pause. Only adjacent, complete parts count.
struct Historical {
    Reply fix;
    uint32_t sample=0;
    uint8_t expected=0;
    bool network=false,cached=false;
    bool take(const SignalFrame& frame){
        auto p=frame.bytes;
        bool second=expected && *p==expected;
        expected=0;
        if(second)return fix.coordinates(p,true) && (!network || (fix.speed==65535 && fix.bearing==255));
        if((*p!=0x2a && *p!=0x28) || !PcfClock::valid(u32(p+5)) || u16(p+9)>=1000)return false;
        network=*p==0x28;sample=network?u32(p+15):0;cached=network && p[19];
        fix={};fix.at=frame.at;fix.age=u32(p+11);
        // SignalQueue zero-fills the legacy 15-byte GPS header.
        if(!network)fix.uncertainty={p[15],p[16]};
        fix.utcMs=1000LL*u32(p+5)+u16(p+9)+fix.age;
        expected=*p+1;return false;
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
    RollingInbox rolling;
    void reset(){head=tail=losses=0;forecast.reset();rolling.count=0;}
    bool push(const uint8_t* p,unsigned n,uint32_t now){
        auto t=tail.load();
        // Reject the write so a lost fragment stays in the phone outbox.
        if(losses.load() || t-head.load()==Limit){++losses;return false;}
        auto& f=frames[t%Limit];
        f.at=now;memset(f.bytes,0,sizeof f.bytes);memcpy(f.bytes,p,n);tail=t+1;return true;
    }
    bool pop(SignalFrame& f){
        auto h=head.load();
        if(tail.load()==h)return false;
        f=frames[h%Limit];head=h+1;return true;
    }
};

// The last acknowledgement can be lost after a complete epoch arrived.
// Use measurement time for both duplicate detection and correlation,
// including the first retry after the Bluetooth controller restarts.
struct CodeHistory {
    static constexpr unsigned Limit=256;
    int64_t stamps[Limit]{};
    unsigned next=0;
    float gap(int64_t utcMs)const{
        int64_t nearest=INT64_MAX;
        for(auto t:stamps)if(t){
            int64_t dt=std::llabs(t-utcMs);
            if(!dt)return 0;
            nearest=std::min(nearest,dt);
        }
        return nearest==INT64_MAX?-1.f:nearest*.001f;
    }
    void applied(int64_t utcMs){stamps[next++%Limit]=utcMs;}
};

struct SignalStream {
    using Epoch=ridebook::pixel::Epoch;
    using Orbits=ridebook::pixel::Orbits;
    Orbits nav;
    Epoch epoch;
    Sky sky;
    uint8_t block[40];
    unsigned part=0,sv=0,remain=0,needed=0;
    void begin(){part=remain=needed=0;}
    enum Event {None,Broadcast,Orbit,Codes,Survey};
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
        case 0x27:{
            auto utc=p+(op==0x27?10:8);
            uint32_t age=op==0x27?u32(p+6):u16(p+6);
            if(!x || x>Epoch::Limit || age>INT32_MAX || !PcfClock::valid(u32(utc)) || u16(utc+4)>=1000)break;
            epoch.at=f.at-age;epoch.utcMs=1000LL*u32(utc)+u16(utc+4);
            epoch.n=0;remain=x;break;
        }
        case 0x24:{
            if(!remain || !x || x>32){remain=0;break;}
            auto& m=epoch.rows[epoch.n++];
            m.sv=x;m.txNs=0;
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
        }
        return None;
    }
};
}
