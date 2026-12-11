// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
#include "casic_survey.h"
namespace badge {
// Type 10: bytes from one CASIC payload, split across consecutive CRC-protected flight records.
// Keep 12,000 slots for the ordinary ride recorder. No other partition or write path is used.
struct RawFlight {
    static constexpr unsigned Reserve=12000,RoundRoom=128,Start=offsetof(FlightRow,tod),Width=offsetof(FlightRow,kind)-Start;
    static_assert(Start==16 && Width==54 && offsetof(FlightRow,view)==75);
    template<class IO> static bool room(const FlightLog<IO>& f){return f.enabled && f.next+Reserve+RoundRoom<=f.Capacity;}
    template<class IO> static unsigned append(FlightLog<IO>& f,uint32_t boot,uint32_t ms,uint32_t round,
                                              CasicSample::Part part,const uint8_t* src,unsigned n){
        if(!n || n>CasicSample::MaxPayload || !src || !f.enabled)return 0;
        unsigned slots=(n+Width-1)/Width;
        if(f.next+Reserve+slots>f.Capacity)return 0;
        FlightRow r;r.boot=boot;r.ms=ms;r.utc=round;r.kind=10;r.flags=part;r.groups=slots;r.view=1;
        auto payload=reinterpret_cast<uint8_t*>(&r)+Start;
        for(unsigned i=0;i<slots;++i){
            unsigned count=std::min(n-i*Width,Width);memcpy(payload,src+i*Width,count);
            if(count<Width)memset(payload+count,0,Width-count);
            r.sigma=i;r.listed=count;if(!f.add(r))return 0;
        }
        return slots;
    }
};
}
