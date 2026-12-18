// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
#include <cmath>
#include <cstring>

namespace badge {
// Android NETWORK_PROVIDER. The UTC and elapsed-time token describe the
// original measurement. Delivery can follow another request or a reboot.
struct ProviderLocation {
    int64_t utcMs=0;
    uint32_t tick=0,sample=0;
    int32_t lat=0,lon=0; // E7
    float radius=0;       // horizontal 68% circle, metres
    bool cached=false;
    bool valid()const{
        return utcMs>=1000 && utcMs/1000<=UINT32_MAX && lat>=-900000000 && lat<=900000000 &&
               lon>=-1800000000 && lon<=1800000000 && radius>0 && std::isfinite(radius);
    }
    FlightRow record(uint32_t boot,uint32_t now,uint32_t request,bool current)const{
        FlightRow r;r.kind=FlightRow::Provider;r.boot=boot;r.ms=now;r.tod=request;
        r.utc=utcMs/1000;r.chain=utcMs%1000;r.age=now-tick;r.station=sample;
        r.x=lon;r.y=lat;r.flags=(cached?1:0)|(current?2:0);
        memcpy(&r.prior,&radius,sizeof(radius));return r;
    }
    bool decode(const FlightRow& r){
        if(r.kind!=FlightRow::Provider || (r.flags&~1)!=2 || r.age>INT32_MAX || r.chain<0 || r.chain>=1000)return false;
        utcMs=int64_t(r.utc)*1000+r.chain;tick=r.ms-r.age;sample=r.station;
        lat=r.y;lon=r.x;cached=r.flags&1;memcpy(&radius,&r.prior,sizeof(radius));return valid();
    }
};
}
