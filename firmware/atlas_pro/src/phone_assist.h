// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include "pcf_clock.h"

namespace badge::phone {
// Each transfer fits a default ATT MTU. The request id belongs to one radio window.
enum Kind : uint8_t {Pair=0, Sync=1, Locate=2};
enum Screen : uint8_t {Idle, Search, Compare, Bonding, Ready, Off, Forget, Timeout, Error, Forgotten, Located, ClockOnly, Received};
inline uint32_t zoneKey(const char* label){
    uint32_t key=2166136261u;
    while(*label){key^=uint8_t(*label++);key*=16777619u;}
    return key;
}
inline uint16_t u16(const uint8_t* b){return b[0]|uint16_t(b[1])<<8;}
inline uint32_t u32(const uint8_t* b){return u16(b)|uint32_t(u16(b+2))<<16;}
struct Request {
    Kind kind=Pair;uint32_t id=0;
    void bytes(uint8_t* out)const{
        out[0]=1;out[1]=kind;out[2]=kind==Locate?15:0;out[3]=25;
        for(int i=0;i<4;i++)out[4+i]=uint8_t(id>>(8*i));
    }
};
struct Reply {
    int64_t utcMs=0;uint32_t zone=0,at=0;
    int32_t lat=0,lon=0;
    uint16_t speed=65535,radius=0,age=0;
    uint8_t bearing=255;
    bool complete=false;
    // The clock is sampled just before transmission. An optional fix has its
    // own elapsed age relative to this time. Never date a cached fix as new.
    bool take(Request req,const uint8_t* p,unsigned n,uint32_t now){
        if(complete || n<5 || u32(p+1)!=req.id)return false;
        if(!utcMs && n==15 && (p[0]==0x10 || (req.kind==Locate && p[0]==0x11))){
            if(!PcfClock::valid(u32(p+5)) || u16(p+9)>=1000)return false;
            utcMs=1000LL*u32(p+5)+u16(p+9);zone=u32(p+11);at=now;
            complete=p[0]==0x10;return true;
        }
        if(!utcMs || n!=20 || p[0]!=0x12 || now-at>5000)return false;
        lat=int32_t(u32(p+5));lon=int32_t(u32(p+9));radius=u16(p+13);
        speed=u16(p+15);bearing=p[17];age=u16(p+18);
        if(lat< -900000000 || lat>900000000 || lon< -1800000000 || lon>1800000000 ||
           !radius || radius>60 || age>5000 || (speed!=65535 && speed>14000) ||
           (bearing!=255 && bearing>=180))return false;
        complete=true;return true;
    }
    bool usable(uint32_t now,bool fixed,uint32_t last)const{
        return complete && radius && now-at<=5000 && age+uint64_t(now-at)<=8000 &&
            (!fixed || int32_t(at-age-last)>3000);
    }
};
struct Planner {
    bool tried=false;uint32_t sent=0,misses=0;
    bool due(uint32_t now,uint32_t loss,bool useful,bool retry)const{
        if(tried && now-sent<(600000u<<std::min(misses,3u)))return false;
        return retry || loss>=600000 || (useful && loss>=60000);
    }
    void start(uint32_t now){tried=true;sent=now;}
    void result(bool heard){misses=heard?0:std::min(3u,misses+1);}
};
}
