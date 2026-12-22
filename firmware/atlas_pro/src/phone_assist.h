// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include "pcf_clock.h"
#include "phone_power.h"
#include "../../../tools/field_atlas/motion_quality.hpp"

namespace badge::phone {
// Each transfer fits a default ATT MTU. The request id belongs to one radio window.
// CheckCache is local. On the wire it is a zero-duration SYNC. An older
// phone sends a clock, so even a mixed installation cannot trigger GPS.
enum Kind : uint8_t {Pair=0, Sync=1, Locate=2, CheckCache=3, MotionOnly=4};
enum class LinkEnd : uint8_t {Delivered,StartFailed,Expired,RadioError,Disconnected,Cancelled};
enum Screen : uint8_t {Idle, Search, Compare, Bonding, Ready, Off, Forget, Timeout, Error, Forgotten, Located, ClockOnly, SearchingGPS, Miss, Coarse, Limited, Reserve, Disabled, Unavailable, Stale, Local, Received};
// Keep radio availability, acquisition and position delivery distinct.
// A cached position can accompany a refusal or a real search miss.
enum Reason : uint8_t {None, NoFix, Wide, Budget, LowBattery, GPSOff, Fault, TooOld, Cached, Acquired};
inline Screen outcome(Reason reason){
    constexpr Screen pages[]={ClockOnly,Miss,Coarse,Limited,Reserve,Disabled,Unavailable,Stale,Located,Located};
    return pages[reason];
}
inline uint32_t zoneKey(const char* label){
    uint32_t key=2166136261u;
    while(*label){key^=uint8_t(*label++);key*=16777619u;}
    return key;
}
inline uint16_t u16(const uint8_t* b){return b[0]|uint16_t(b[1])<<8;}
inline uint32_t u32(const uint8_t* b){return u16(b)|uint32_t(u16(b+2))<<16;}
struct Request {
    Kind kind=Pair;uint32_t id=0;bool manual=false,raw=false,history=false,forecast=false,network=false,report=false;
    bool nightReady=false;
    const NightMark* mark=nullptr;
    // Profile 24 advertises a dated cache pair. Older apps interpret it
    // as a 24 m stop target. The original raw profile uses 25.
    static constexpr uint8_t HistoryProfile=24,ForecastProfile=23,CheckProfile=22,MotionProfile=21;
    // The automatic duration byte also negotiates long-age code frames.
    // Older phones clamp it to 15 seconds and keep the original encoding.
    bool followsJourney(bool automatic)const{return kind==Locate || kind==CheckCache || kind==MotionOnly || (automatic && kind==Sync);}
    bool rolling()const{return kind==MotionOnly || (history && (kind==Locate || kind==CheckCache));}
    bool adaptive()const{return kind==Locate && raw && history && !manual;}
    unsigned seconds()const{return kind!=Locate?0:manual?45:adaptive()?25:15;}
    uint32_t timeout(uint32_t now,uint32_t start,uint32_t readAt,bool connected)const{
        if(kind==Pair)return 100000;
        if(kind==MotionOnly)return connected?16000:12000;
        if(kind==CheckCache){
            // Give the locked phone the same discovery time as Locate.
            // A late encrypted read still needs the provider's 3 s window
            // and time to send both the history and the final reply.
            if(!connected)return 12000;
            if(!readAt || int32_t(now-readAt)<0)return 16000;
            return std::max(16000u,uint32_t(readAt-start)+6000u);
        }
        if(raw && kind==Locate && readAt && int32_t(now-readAt)>=0)
            return uint32_t(readAt-start)+(seconds()+10)*1000u;
        if(!manual)return kind==Sync?30000:connected?36000:12000;
        // Allow for discovery on a locked phone before its GPS starts.
        if(!readAt || int32_t(now-readAt)<0)return 40000;
        return std::min(95000u,uint32_t(readAt-start)+55000u);
    }
    void bytes(uint8_t* out)const{
        out[0]=1;out[1]=kind==CheckCache || kind==MotionOnly?Sync:kind;
        // Pre-1.16 phones clamp the unsigned duration to a 15 s search.
        out[2]=seconds()|(report && kind==Locate && !manual?128:0);
        out[3]=kind==MotionOnly?MotionProfile:kind==CheckCache?CheckProfile:forecast?ForecastProfile:raw && history?HistoryProfile:25;
        // Sidecar 1.13 masks the raw profile to five bits. Bit 5 adds
        // a distinct provider source and leaves both search budgets intact.
        if(kind==Locate)out[3]|=128|(raw?64:0)|(network && raw && history?32:0);
        for(int i=0;i<4;i++)out[4+i]=uint8_t(id>>(8*i));
    }
    // Keep the first encrypted read unchanged. Sidecar 1.22 repeats
    // the read to get capabilities for this nonce, before starting GPS.
    unsigned read(uint8_t* out,bool repeat)const{
        bytes(out);
        if(kind==Sync && mark)return mark->append(out);
        if(repeat && kind==Sync && nightReady){out[8]=4;return 9;}
        if(!repeat || (kind!=Locate && kind!=CheckCache))return 8;
        out[8]=1|(rolling()?2:0); // fix uncertainty, then batched accelerometer scores
        return 9;
    }
};
struct Reply {
    int64_t utcMs=0;uint32_t zone=0,at=0;
    int32_t lat=0,lon=0;
    float radius=0;
    uint16_t speed=65535;uint32_t age=0;
    uint8_t bearing=255;
    field::MotionQuality uncertainty{};
    Reason reason=None;uint16_t detail=0;
    bool complete=false,night=false;
    uint8_t checked=0; // 0: legacy clock, 1: GPS cache, 2: network sharing enabled
    // The clock is sampled just before transmission. An optional fix has its
    // own elapsed age relative to this time. Never date a cached fix as new.
    bool take(Request req,const uint8_t* p,unsigned n,uint32_t now){
        if(complete || n<5 || u32(p+1)!=req.id)return false;
        if(req.mark){
            if(req.kind!=Sync || n!=5 || *p!=0x15)return false;
            complete=true;return true;
        }
        bool arm=req.kind==Sync && req.nightReady && n==16 && *p==0x10 && p[15]==0x15;
        if(arm)--n;
        bool quality=req.kind==Locate && p[0]==0x11 && (n==17 || n==20);
        if(quality)n-=2;
        bool status=req.report && !req.manual && req.kind==Locate;
        bool report=req.kind==Locate && n==18 && ((req.manual && p[0]==0x10) ||
            (status && (p[0]==0x10 || p[0]==0x11)));
        bool check=req.kind==CheckCache && n==16 && p[0]==0x10 && (p[15]==1 || p[15]==2);
        if(!utcMs && (check || report || (n==15 && (p[0]==0x10 || (req.kind==Locate && p[0]==0x11))))){
            if(!PcfClock::valid(u32(p+5)) || u16(p+9)>=1000)return false;
            night=arm;
            if(check)checked=p[15];
            if(report){
                if(!p[15] || p[15]>(status?Acquired:TooOld) || (p[15]==Budget && u16(p+16)>=1440) ||
                   (p[15]==Acquired && p[0]!=0x11))return false;
                reason=Reason(p[15]);detail=u16(p+16);
            }
            if(quality)uncertainty={p[n],p[n+1]};
            utcMs=1000LL*u32(p+5)+u16(p+9);zone=u32(p+11);at=now;
            complete=p[0]==0x10;return true;
        }
        if(!utcMs || n!=20 || (p[0]!=0x12 && p[0]!=0x13))return false;
        age=u16(p+18);
        return coordinates(p,p[0]==0x13);
    }
    bool coordinates(const uint8_t* p,bool extended){
        lat=int32_t(u32(p+5));lon=int32_t(u32(p+9));
        if(extended){
            uint32_t bits=uint32_t(u16(p+13))<<16;
            memcpy(&radius,&bits,sizeof radius); // bfloat16 circle radius in metres
        }else radius=u16(p+13);
        speed=u16(p+15);bearing=p[17];
        if(lat< -900000000 || lat>900000000 || lon< -1800000000 || lon>1800000000 ||
           !(radius>0) || !std::isfinite(radius) || (speed!=65535 && speed>14000) ||
           (bearing!=255 && bearing>=180))return false;
        if(speed==65535)uncertainty.speed=0;
        if(bearing==255)uncertainty.bearing=0;
        complete=true;return true;
    }
    // Type 19 joins one Android exchange to its delivery decision. Keep
    // the full request nonce and radius even when no new motion epoch follows.
    template<class Row> void delivery(Row& row,Request req,bool accepted)const{
        // Low bits 3 are reserved for a historical position.
        row.flags=(req.kind==CheckCache?65u:unsigned(req.kind))|(req.manual?4:0)|(radius?8:0)|(accepted?16:0);
        row.tod=req.id;row.utc=(utcMs-age)/1000;row.chain=(utcMs-age)%1000;
        row.age=ageAt(row.ms);
        row.quality=reason;row.candidates=req.kind==CheckCache?checked:detail;
        if(radius){
            row.x=lon;row.y=lat;
            static_assert(sizeof(row.prior)==sizeof(radius));
            memcpy(&row.prior,&radius,sizeof radius);
        }
    }
    int64_t stamp()const{return utcMs-age;}
    uint32_t tick()const{return at-age;}
    uint32_t ageAt(uint32_t now)const{
        return uint32_t(std::min<uint64_t>(UINT32_MAX,uint64_t(age)+uint32_t(now-at)));
    }
    bool position()const{return complete && radius>0;}
    bool advances(bool fixed,uint32_t last)const{return position() && (!fixed || int32_t(tick()-last)>0);}
};
// A provisional fix, the final reply and a later cache hit can all name
// one Android sample. Its measurement UTC survives each new BLE nonce.
struct PhoneHistory {
    int64_t stamps[16]{};unsigned next=0;
    bool split=false;uint32_t start=0;
    void resetTrip(uint32_t now){start=now;split=true;}
    bool currentTrip(uint32_t age,uint32_t now)const{
        // Ordered millis differences are defined within half the tick
        // range. Preserve the full UTC in the journal beyond that range.
        return age<=INT32_MAX && (!split || age<=uint32_t(now-start));
    }
    bool currentTrip(const Reply& r,uint32_t now)const{return currentTrip(r.ageAt(now),now);}
    uint32_t nearest(int64_t utcMs)const{
        int64_t delta=UINT32_MAX;
        for(auto stamp:stamps)if(stamp)delta=std::min<int64_t>(delta,std::llabs(stamp-utcMs));
        return uint32_t(delta);
    }
    bool contains(int64_t utcMs)const{return !nearest(utcMs);}
    bool insert(const Reply& r){
        if(!r.position() || contains(r.stamp()))return false;
        stamps[next++%16]=r.stamp();return true;
    }
};
struct Planner {
    bool restricted=false;uint32_t since=0,misses=0;
    uint32_t remaining(uint32_t now)const{
        uint32_t wait=600000u<<std::min(misses,3u),age=now-since;
        return restricted && age<wait?wait-age:0;
    }
    void start(uint32_t now){restricted=true;since=now;}
    void result(bool heard,uint32_t now){
        // The phone starts its cooldown after discovery, when GPS starts.
        // Anchor ours after a reply so a faster next connection still qualifies.
        // Without a reply keep the backoff relative to the original attempt.
        if(heard)since=now;
        misses=heard?0:std::min(3u,misses+1);
    }
};
}
