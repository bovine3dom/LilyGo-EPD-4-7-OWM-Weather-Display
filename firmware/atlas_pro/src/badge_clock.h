// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <limits>
#include "world_zones.h"
#include <sys/time.h>
namespace badge {
// Keep the device clock in UTC. Apply the offset at paint time; GTFS keeps its own clock.
struct GpsClock {
    bool known=false;
    static bool valid(int64_t sec){return sec>=946684800 && sec<=std::numeric_limits<time_t>::max() && sec<4102444800LL;}
    template<class Get,class Set>
    bool observe(uint32_t utc,uint32_t tod,uint32_t fixTick,uint32_t now,Get get,Set set){
        uint32_t age=now-fixTick;if(!valid(utc) || age>15000)return false;
        int64_t target=int64_t(utc)*1000000+1000LL*(tod%1000+age);
        if(!known || std::llabs(target-get())>1500000){if(!set(target))return false;}
        known=true;return true;
    }
    void format(char (&out)[6],int64_t stamp,int offset)const{
        out[0]=0;if(!known || !valid(stamp) || offset==WorldZones::Unknown)return;
        unsigned mins=unsigned((stamp+60LL*offset)%86400)/60;
        std::snprintf(out,sizeof(out),"%02u:%02u",mins/60,mins%60);
    }
};
inline int64_t clockUs(){timeval t{};gettimeofday(&t,nullptr);return int64_t(t.tv_sec)*1000000+t.tv_usec;}
inline bool setClockUs(int64_t us){timeval t{};t.tv_sec=time_t(us/1000000);t.tv_usec=us%1000000;return settimeofday(&t,nullptr)==0;}
}
