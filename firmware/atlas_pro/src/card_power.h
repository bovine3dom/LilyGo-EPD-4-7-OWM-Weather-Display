// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
namespace badge {
// Use the existing gauge samples. Each accepted minute stands alone across log rotation and power loss.
struct CardCounters {
    uint32_t writes=0,writeMs=0,synced=0,errors=0;
    uint32_t reads=0,readMs=0,bytes=0,hits=0,frames=0,bases=0;
};
class CardPower {
    CardCounters start{};
    uint32_t begin=0,prev=0;
    int firstCapacity=0,lastCurrent=0;
    int64_t integrated=0;
    unsigned samples=0;
    uint8_t mode=0,light=0;
    bool radio=false,mixed=false;
    void restart(uint32_t now,int remaining,int ma,uint8_t view,uint8_t level,bool gps,const CardCounters& c){
        start=c;begin=prev=now;firstCapacity=remaining;lastCurrent=ma;integrated=0;samples=1;
        mode=view;light=level;radio=gps;mixed=false;
    }
public:
    void gap(){samples=0;}
    bool sample(uint32_t now,int remaining,int ma,int mv,uint8_t view,uint8_t level,bool gps,
                const CardCounters& c,FlightRow& r){
        if(ma>0 || ma< -3000 || mv<2500 || mv>4500){gap();return false;}
        if(remaining<0 || remaining>30000)remaining=-1;
        auto dt=now-prev;
        if(!samples || dt>11000){restart(now,remaining,ma,view,level,gps,c);return false;}
        if(!dt)return false;
        mixed|=mode!=view || light!=level || radio!=gps;
        integrated+=int64_t(lastCurrent+ma)*dt;lastCurrent=ma;prev=now;++samples;
        uint32_t ms=now-begin;if(ms<60000)return false;
        r={};r.ms=now;r.kind=14;r.groups=1;r.view=view;r.sigma=level;
        r.flags=unsigned(gps)|(unsigned(mixed)<<1)|(unsigned(c.errors!=start.errors)<<2);
        r.date=ms;r.speed=remaining;r.planned=mv;r.predicted=int16_t((integrated-ms)/(2LL*ms));
        r.course=remaining>=0 && firstCapacity>=0?firstCapacity-remaining:INT16_MIN;
        r.x=c.writes-start.writes;r.y=c.writeMs-start.writeMs;r.spread=std::min(65535u,unsigned(c.synced-start.synced));
        r.chain=c.reads-start.reads;r.prior=c.readMs-start.readMs;r.age=c.bytes-start.bytes;r.station=c.hits-start.hits;
        r.tod=c.frames-start.frames;r.delay=std::min(32767u,unsigned(c.bases-start.bases));
        restart(now,remaining,ma,view,level,gps,c);
        return true;
    }
};
}
