// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_signals.h"

namespace badge::phone {
// Portable across app updates. Keep the eight 24-bit payload words after
// polarity, status, preamble, HOW and health checks. Use the same decoder
// at restore. The original 40-byte messages stay in the ride journal.
struct OrbitCache {
    static constexpr uint32_t Tag=0x31434e4c,Hour=3600000;
    struct Part {
        uint32_t age;
        uint8_t sv,sub,data[24],reserved[2];
    };
    uint32_t crc=0,tag=Tag;
    int64_t utc=0;
    uint32_t backoff=Hour,n=0;
    Part parts[32*6];
    static_assert(sizeof(Part)==32);
    size_t size()const{return offsetof(OrbitCache,parts)+n*sizeof(Part);}
    // Migration from the original SD journal. Pair a broadcast only with
    // its authenticated phone clock in the same boot and request window.
    static unsigned recover(SignalStream& stream,const FlightRow* rows,unsigned count,
                            uint32_t now,int64_t stamp){
        auto valid=[](const FlightRow& r){
            return r.tag==FlightRow{}.tag &&
                ridebook::record_crc(reinterpret_cast<const uint8_t*>(&r),offsetof(FlightRow,crc))==r.crc;
        };
        unsigned recovered=0;
        for(unsigned i=0;i<count;++i){
            auto& r=rows[i];
            if(r.kind!=20 || !valid(r))continue;
            for(unsigned j=0;j<count;++j){
                auto& a=rows[j];
                if(a.kind!=19 || r.boot!=a.boot || r.tod!=a.tod || !PcfClock::valid(a.utc) ||
                   a.chain<0 || a.chain>=1000 || a.age>120000 || !valid(a))continue;
                int64_t dt=int32_t(r.ms-a.ms);
                if(std::abs(dt)>120000)continue;
                int64_t age=stamp-(a.utc*1000LL+a.chain+a.age+dt);
                if(age< -2000 || age>2*Hour)continue;
                auto at=now-uint32_t(std::max<int64_t>(0,age));
                stream.nav.receive(r.listed,r.sigma,r.groups,
                    reinterpret_cast<const uint8_t*>(&r)+offsetof(FlightRow,date),at);
                if(!stream.refreshed || int32_t(at-stream.lastCollect)>0){
                    stream.refreshed=true;stream.lastCollect=at;
                }
                ++recovered;break;
            }
        }
        return recovered;
    }
    uint32_t checksum()const{
        return ridebook::record_crc(reinterpret_cast<const uint8_t*>(this)+4,size()-4);
    }
    void save(const SignalStream& stream,uint32_t now,int64_t stamp){
        utc=stamp;n=0;
        backoff=stream.refreshed?std::min(Hour,now-stream.lastCollect):Hour;
        auto gps=(stamp-ridebook::pixel::EpochMs)/1000+18;
        for(unsigned i=0;i<32;++i){
            auto& c=stream.nav.channels[i];unsigned mask=c.freshParts(now);
            auto keep=[&](unsigned j,const uint32_t* words,bool active){
                auto& r=parts[n++];r={};r.sv=i+1;r.sub=(j+1)|(active?128:0);
                r.age=active?0:now-c.at[j];
                for(unsigned k=0;k<24;++k)r.data[k]=words[2+k/3]>>(8*(k%3));
            };
            // In the usual case the three live parts also restore the orbit.
            if(c.active.valid(gps/604800,gps%604800) &&
               (mask!=7 || memcmp(c.words,c.activeWords,sizeof c.words)))
                for(unsigned j=0;j<3;++j)keep(j,c.activeWords[j],true);
            for(unsigned j=0;j<3;++j)if(mask&(1u<<j))keep(j,c.words[j],false);
        }
        crc=checksum();
    }
    bool restore(SignalStream& stream,size_t bytes,uint32_t now,int64_t stamp)const{
        if(bytes<offsetof(OrbitCache,parts) || tag!=Tag || n>32*6 || size()!=bytes || crc!=checksum() ||
           !PcfClock::valid(utc/1000) || !PcfClock::valid(stamp/1000) || utc>stamp+2000)return false;
        int64_t elapsed=std::max<int64_t>(0,stamp-utc);
        if(elapsed>4*Hour)return true; // Full GPS fit window, including the future half.
        if(backoff+elapsed<Hour){stream.refreshed=true;stream.lastCollect=now-uint32_t(backoff+elapsed);}
        auto gps=(stamp-ridebook::pixel::EpochMs)/1000+18;
        for(unsigned i=0;i<n;++i){
            auto& r=parts[i];unsigned sub=r.sub&127;
            if(!r.sv || r.sv>32 || !sub || sub>3)continue;
            uint32_t w[10]={0x8b0000u,sub<<2};
            for(unsigned k=0;k<24;++k)w[2+k/3]|=uint32_t(r.data[k])<<(8*(k%3));
            // Reconstruct a complete issue even if one of its pieces has
            // since expired for assembly. TOE and TOC gate its actual use.
            auto& ch=stream.nav.channels[r.sv-1];
            stream.nav.accept(r.sv,sub,w,now);
            if((r.sub&128) && sub==3)ch.mask=0;
        }
        for(unsigned i=0;i<n;++i){
            auto& r=parts[i];
            if(r.sv && r.sv<=32 && r.sub && r.sub<=3)
                stream.nav.channels[r.sv-1].at[r.sub-1]=now-uint32_t(std::min<int64_t>(2*Hour+1,elapsed+r.age));
        }
        for(auto& c:stream.nav.channels){
            c.mask=c.freshParts(now);
            if(!c.active.valid(gps/604800,gps%604800))c.active={};
        }
        return true;
    }
};
}
