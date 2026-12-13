// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "run_plan.hpp"
#include "ride_record.hpp"
namespace ridebook {
struct SignalStrip {
    const uint8_t* data=nullptr;
    unsigned count=0;
    float proximity(float chain,int dir,float v,float sigma)const{
        if(!count || !dir)return 0;
        // The antenna rides behind the cab. Marginalise an uncertain
        // 120 m offset and GPS error. Adjacent heads share one vote.
        float target=chain+dir*(v*v/(2*TrainRates::Brake)+120);
        float best=INFINITY;
        for(unsigned j=0;j<count;++j){
            auto code=u16(data+2*j);
            if((code&1)!=(dir<0))continue;
            best=std::min(best,fabsf(10.f*(code>>1)-target));
        }
        float scale=hypotf(100.f,sigma);
        return (100/scale)*expf(-.5f*best*best/(scale*scale));
    }
};
// The caller owns the small immutable sheet. The pilot uses the last strip.
struct RailSignals {
    const uint8_t* offsets=nullptr;
    unsigned lines=0;
    bool open(const uint8_t* data,size_t bytes,uint32_t book,uint32_t pilot,unsigned fieldLines){
        *this={};
        if(!data || !fieldLines || fieldLines>128 || bytes<18+2*(fieldLines+2) ||
           std::memcmp(data,"FSG1",4) || u32(data+4)!=record_crc(data+8,bytes-8) ||
           u32(data+8)!=book || u32(data+12)!=pilot ||
           u16(data+16)!=fieldLines+1 || u16(data+18))return false;
        const auto p=data+18,words=p+2*(fieldLines+2);
        unsigned n=0;
        for(unsigned i=0;i<=fieldLines;++i){
            unsigned end=u16(p+2*i+2);
            if(end<n || 2*end>size_t(data+bytes-words))return false;
            for(unsigned k=n+1;k<end;++k)if(u16(words+2*k)<=u16(words+2*k-2))return false;
            n=end;
        }
        if(words+2*n!=data+bytes)return false;
        lines=fieldLines;offsets=p;return true;
    }
    SignalStrip at(int line)const{
        if(!offsets || line < -1 || line>=int(lines))return {};
        unsigned i=line<0?lines:unsigned(line);
        unsigned first=u16(offsets+2*i),next=u16(offsets+2*i+2);
        return {offsets+2*(lines+2+first),next-first};
    }
};
}
