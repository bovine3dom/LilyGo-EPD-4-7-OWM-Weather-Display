// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ridebook::pixel {
// CASIC MSG-GPSEPH, 08/07. Preserve the signed broadcast quantisation for
// both the L1 range model and the receiver. All wire values are little-endian.
struct PredictedGps {
    static constexpr int64_t Origin=315964800-18,Week=604800,Step=7200;
    uint8_t bytes[82]{};
    static uint16_t get16(const uint8_t* b){return b[0]|uint16_t(b[1])<<8;}
    static uint32_t get32(const uint8_t* b){return get16(b)|uint32_t(get16(b+2))<<16;}
    uint32_t word(unsigned i)const{return get32(bytes+6+i);}
    uint16_t half(unsigned i)const{return get16(bytes+6+i);}
    unsigned sv()const{return bytes[74];}
    unsigned ura()const{return bytes[72];}
    bool intact()const{
        if(get16(bytes)!=0xceba || get32(bytes+2)!=0x07080048 || !sv() || sv()>32 ||
           ura()>15 || bytes[73] || bytes[75]!=3 || half(50)>=1024 || half(48)*16>=Week ||
           word(52)!=half(48) || word(4)<5000u*524288 || word(4)>5300u*524288 ||
           word(8)>.03*8589934592. || int32_t(word(56))< -2097152 || int32_t(word(56))>2097151)return false;
        uint32_t sum=0;
        for(unsigned j=4;j<72;j+=4)sum+=word(j);
        return word(0)==sum && word(72)==0x07080048u+sum+sum;
    }
    int64_t reference(int64_t utc)const{
        int64_t w=half(50),current=(utc-Origin)/Week;
        return Origin+(w+((current-w+512)/1024)*1024)*Week+half(48)*16;
    }
    template<class Orbit> void decode(Orbit& o)const{
        constexpr double pi=3.141592653589793;
        o.week=half(50);o.toc=o.toe=half(48)*16;
        o.root=word(4)*0x1p-19;o.e=word(8)*0x1p-33;
        o.omega=int32_t(word(12))*(pi*0x1p-31);o.m0=int32_t(word(16))*(pi*0x1p-31);
        o.tilt=int32_t(word(20))*(pi*0x1p-31);o.node=int32_t(word(24))*(pi*0x1p-31);
        o.nodeRate=int32_t(word(28))*(pi*0x1p-43);o.dn=int16_t(half(32))*(pi*0x1p-43);
        o.tiltRate=int16_t(half(34))*(pi*0x1p-43);
        o.cuc=int16_t(half(36))*0x1p-29;o.cus=int16_t(half(38))*0x1p-29;
        o.crc=int16_t(half(40))*0x1p-5;o.crs=int16_t(half(42))*0x1p-5;
        o.cic=int16_t(half(44))*0x1p-29;o.cis=int16_t(half(46))*0x1p-29;
        o.af0=int32_t(word(56))*0x1p-31;o.af1=int16_t(half(60))*0x1p-43;
        o.af2=int8_t(bytes[68])*0x1p-55;o.tgd=int8_t(bytes[69])*0x1p-31;
    }
};
static_assert(sizeof(PredictedGps)==82);

// One two-hour slot for all available PRNs. Absolute seconds avoid both the
// Sunday rollover and accepting a week-old record with the same time of week.
struct ForecastPage {
    uint32_t start=0,reference=0,mask=0;
    PredictedGps records[32];
    bool covers(int64_t utc)const{
        return mask && utc>=start && utc<int64_t(start)+PredictedGps::Week &&
               utc>=int64_t(reference)-PredictedGps::Step && utc<=int64_t(reference)+PredictedGps::Step;
    }
    bool contains(unsigned sv)const{return sv && sv<=32 && (mask&(1u<<(sv-1)));}
    bool add(const PredictedGps& r,int64_t utc){
        if(!r.intact() || contains(r.sv()))return false;
        auto t=r.reference(utc);
        if(t<start || t>=int64_t(start)+PredictedGps::Week || (mask && t!=reference))return false;
        reference=t;mask|=1u<<(r.sv()-1);records[r.sv()-1]=r;
        return covers(utc);
    }
    bool intact()const{
        if(!mask || start<1577836800 || start>INT32_MAX-PredictedGps::Week || !covers(reference))return false;
        for(unsigned i=0;i<32;++i)if(contains(i+1)){
            auto& r=records[i];
            if(!r.intact() || r.sv()!=i+1 || r.reference(start)!=reference)return false;
        }
        return true;
    }
    bool newerThan(const ForecastPage& old)const{
        return start>old.start || (start==old.start && reference>old.reference);
    }
};
}
