// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_meter.hpp"
#include <cstring>
#include <limits>

namespace ridebook {
// An optional local summary. Pass zeros for an unknown UTC/date/feed, and UINT32_MAX for an unknown run.
struct Identity {uint32_t sequence;uint64_t start_utc;uint32_t service_date,run;uint64_t feed_tag;const char* label;};
constexpr size_t MaxRecord=64+31+13*RideMeter::Slots;
inline uint32_t record_crc(const uint8_t* p,size_t n){
    // A long replay verifies several MB before the first station. Fold a
    // byte at a time with the same reflected polynomial as the RID writer.
    struct Table {
        uint32_t entries[256]{};
        constexpr Table(){
            for(unsigned i=0;i<256;++i){
                uint32_t v=i;
                for(int b=0;b<8;++b)v=(v>>1)^((0u-(v&1u))&0xedb88320u);
                entries[i]=v;
            }
        }
    };
    static constexpr Table table{};
    uint32_t v=~0u;
    for(size_t i=0;i<n;++i)v=table.entries[(v^p[i])&255]^(v>>8);
    return ~v;
}
inline size_t encode_record(uint8_t* out,size_t capacity,const RideMeter& m,const Identity& id,
                            const Visit* visits,unsigned count,unsigned excess){
    size_t label=id.label?std::strlen(id.label):0,n=64+label+13*count;
    if(label>31 || count>RideMeter::Slots || n>capacity)return 0;
    auto dst=out;auto put=[&](uint64_t x,int bytes){while(bytes--){*dst++=uint8_t(x);x>>=8;}};
    auto sec=[&](uint64_t ms){put(std::min<uint64_t>(ms/1000,UINT32_MAX),4);};
    std::memcpy(dst,"TRP1",4);dst+=4;put(n,2);put(count,1);put(label,1);put(id.sequence,4);
    put(id.start_utc,8);put(id.service_date,4);put(id.run,4);put(id.feed_tag,8);
    sec(m.elapsed_ms);sec(m.observed_ms);sec(m.moving_ms);sec(m.visit_ms);
    for(unsigned q:{50u,90u,95u})put(uint16_t(m.moving_quantile(q)),2); // 65535: no moving samples
    put(std::min(excess,65535u),2);if(label){std::memcpy(dst,id.label,label);dst+=label;}
    for(unsigned i=0;i<count;++i){const auto& v=visits[i];put(v.station,4);sec(v.first_ms);sec(v.observed_ms());put(v.arrival_seen|unsigned(v.departure_seen)<<1,1);}
    put(record_crc(out,n-4),4);return n;
}
inline size_t encode_record(uint8_t* out,size_t capacity,const RideMeter& m,const Identity& id){
    return encode_record(out,capacity,m,id,m.visits.data(),m.visit_count,m.excess_visits);
}
// Check one complete record before committing it and when scanning a journal after power loss.
inline bool valid_record(const uint8_t* p,size_t n){
    if(n<64 || n>MaxRecord || std::memcmp(p,"TRP1",4) || size_t(p[4]+256*p[5])!=n ||
       p[6]>RideMeter::Slots || p[7]>31 || size_t(64+13*p[6]+p[7])!=n)return false;
    uint32_t got=0;for(int i=0;i<4;++i)got|=uint32_t(p[n-4+i])<<(8*i);
    return got==record_crc(p,n-4);
}
}
