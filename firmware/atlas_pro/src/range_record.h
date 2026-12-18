// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
#include "../../../tools/ridebook/phone_orbits.hpp"

namespace badge::phone {
// RID v1 extension: one epoch header and two rows per satellite. The 52
// bytes after UTC end just before kind. All values use little endian, as
// in the rest of the ride file. There are no model outputs in this group.
struct RangePiece {
    using Observation=ridebook::pixel::RangeObservation;
    int64_t utcMs=0;
    uint32_t at=0,nearest=UINT32_MAX;
    uint8_t index=0,count=0;
    Observation channel;
};
struct RangeRecord {
    using Observation=RangePiece::Observation;
    using Epoch=ridebook::pixel::Epoch;
    static constexpr unsigned Half=52;
    static_assert(sizeof(Observation)==2*Half && sizeof(ridebook::pixel::Code)==32 &&
                  offsetof(Observation,xyz)==32 && offsetof(Observation,ura)==100);
    static_assert(offsetof(FlightRow,tod)==16 && offsetof(FlightRow,kind)>=16+Half);
    static constexpr unsigned size(unsigned n){return 1+2*n;}
    // Keep an audit trail also for codes that overlap a phone solution
    // and samples for which the current orbit cache has too few channels.
    enum : uint8_t {Eligible=1,Shared=2,Unresolved=3};
    template<class Emit> static void write(uint32_t boot,uint32_t now,uint32_t request,const Epoch& e,
                                          const Observation* channels,uint8_t status,uint32_t nearest,Emit emit){
        FlightRow r;r.boot=boot;r.ms=now;r.utc=e.utcMs/1000;r.chain=e.utcMs%1000;r.age=now-e.at;
        r.groups=e.n;r.tod=request;r.kind=FlightRow::Codes;r.flags=status;r.station=nearest;emit(r);
        r.kind=FlightRow::Channel;
        for(unsigned i=0;i<2*e.n;++i){
            r.sigma=i;r.listed=channels[i/2].m.sv;
            memcpy(reinterpret_cast<uint8_t*>(&r)+16,reinterpret_cast<const uint8_t*>(channels)+i*Half,Half);
            emit(r);
        }
    }
    // Buffer a single channel. The consumer must assemble all channels
    // from the same epoch before it updates the distribution.
    struct Decoder {
        RangePiece current;
        uint32_t boot=0,ms=0;
        unsigned next=0;
        bool take(const FlightRow& r,RangePiece& out){
            if(r.kind==FlightRow::Codes){
                current={};next=0;
                if(r.flags!=Eligible || r.groups<2 || r.groups>Epoch::Limit || r.age>INT32_MAX ||
                   !r.utc || r.chain<0 || r.chain>=1000)return false;
                boot=r.boot;ms=r.ms;current.at=ms-r.age;current.utcMs=int64_t(r.utc)*1000+r.chain;
                current.count=r.groups;current.nearest=r.station;return false;
            }
            if(!current.count || r.kind!=FlightRow::Channel || r.boot!=boot || r.ms!=ms || r.flags!=Eligible ||
               r.utc!=current.utcMs/1000 || r.groups!=current.count || r.sigma!=next){current.count=0;return false;}
            memcpy(reinterpret_cast<uint8_t*>(&current.channel)+(next%2)*Half,reinterpret_cast<const uint8_t*>(&r)+16,Half);
            if(current.channel.m.sv!=r.listed || !r.listed || r.listed>32){current.count=0;return false;}
            if(++next%2)return false;
            out=current;
            if(++current.index==current.count)current.count=0;
            return true;
        }
    };
};
}
