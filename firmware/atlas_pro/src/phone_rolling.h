// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_assist.h"
#include "ride_flight.h"

namespace badge::phone {
// Android elapsed time identifies the samples across retries. A separate
// age maps them onto the receiver clock, even after a GPS clock correction.
struct RollingBatch {
    static constexpr unsigned Type=0x14,Limit=9,Step=3000,MaxAge=180000;
    uint32_t request=0,phoneEnd=0,end=0,age=0;
    uint8_t count=0,first=0;
    int8_t scores[Limit]{};
    uint32_t back(unsigned i)const{return (count-1-i)*Step;}
    bool valid()const{
        if(!count || count>Limit || first>count || age>MaxAge || age%4)return false;
        for(unsigned i=0;i<count;++i)if(scores[i]==INT8_MIN)return false;
        return true;
    }
    bool take(Request req,const uint8_t* p,unsigned n,uint32_t now){
        if(!req.rolling() || n<=11 || n>11+Limit || *p!=Type || u32(p+1)!=req.id)return false;
        request=req.id;phoneEnd=u32(p+5);age=4u*u16(p+9);end=now-age;
        first=0;count=n-11;memcpy(scores,p+11,count);
        return valid();
    }
    void trim(uint32_t now,uint32_t since){
        while(first<count && now-end+back(first)+Step>now-since)++first;
    }
    FlightRow record(uint32_t boot,uint32_t now,uint16_t applied)const{
        FlightRow r;r.boot=boot;r.ms=now;r.kind=FlightRow::Rolling;r.flags=1;
        r.tod=request;r.date=phoneEnd;r.station=age;r.age=now-end;
        r.listed=count;r.groups=first;r.candidates=applied;
        memcpy(reinterpret_cast<uint8_t*>(&r)+offsetof(FlightRow,x),scores,count);
        return r;
    }
    bool decode(const FlightRow& r){
        if(r.kind!=FlightRow::Rolling || r.flags!=1 || !r.listed || r.listed>Limit ||
           r.age<r.station || r.age-r.station>120000)return false;
        request=r.tod;phoneEnd=r.date;age=r.station;end=r.ms-r.age;
        first=r.groups;count=r.listed;
        memcpy(scores,reinterpret_cast<const uint8_t*>(&r)+offsetof(FlightRow,x),count);
        return valid();
    }
};
// One writer during the encrypted window. Read only after radio teardown.
struct RollingInbox {
    static constexpr unsigned Limit=6;
    RollingBatch frames[Limit];
    unsigned count=0;
    bool push(Request req,const uint8_t* p,unsigned n,uint32_t at){
        if(count==Limit || !frames[count].take(req,p,n,at))return false;
        ++count;return true;
    }
};
struct RollingHistory {
    bool any=false;
    uint32_t stamp=0,at=0;
    // The phone sends in time order. A lost ACK can change the packet
    // boundaries. Check individual ends, independent of BLE latency.
    template<class Apply> uint16_t each(const RollingBatch& b,Apply apply){
        uint16_t used=0;
        for(unsigned i=b.first;i<b.count;++i){
            uint32_t id=b.phoneEnd-b.back(i),end=b.end-b.back(i);
            if(any && int32_t(end-at)<=int32_t(RollingBatch::MaxAge) &&
               int32_t(id-stamp)<int32_t(RollingBatch::Step))continue;
            stamp=id;at=end;any=true;
            if(apply(end-RollingBatch::Step,end,b.scores[i]/127.f))used|=1u<<i;
        }
        return used;
    }
};
// Only a recent accelerometer sample can opt in. A clock alone ends polling.
// A lost link gets one slower retry. Ordinary Assist can always restart it.
struct RollingWindow {
    static constexpr uint32_t Interval=120000;
    bool armed=false,retry=false;
    uint32_t since=0;
    void result(uint32_t now,bool delivered,bool fresh){
        since=now;
        if(fresh){armed=true;retry=false;}
        else if(delivered || retry)armed=retry=false;
        else retry=armed;
    }
    // A scheduled search or location check has priority. Reserve the full
    // radio timeout and four seconds for the phone to resume scanning.
    static bool fits(uint32_t gpsWait,uint32_t checkWait,uint32_t offerWait){
        return !offerWait && (!gpsWait || gpsWait>20000) && (!checkWait || checkWait>20000);
    }
    bool due(uint32_t now,uint32_t loss,bool timed,bool endurance)const{
        uint32_t age=now-since;
        return armed && timed && !endurance && loss>=15000 && age<600000 && age>=Interval*(retry?2u:1u);
    }
};
}
