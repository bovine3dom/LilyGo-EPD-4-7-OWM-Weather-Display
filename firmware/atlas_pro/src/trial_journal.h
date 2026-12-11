// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "battery_trial.h"
#include <cstdio>
namespace badge::trial {
struct Head {uint32_t tag=RunTag,id=0,closed=0;bool valid()const{return tag==RunTag && id && closed<=1;}};
// 5 s samples: exact milliseconds, battery mV and discharge mA, frame counter modulo 512.
struct Raw {
    uint16_t age,lo,hi;
    uint32_t bits()const{return uint32_t(hi)<<16|lo;}
    int mv()const{unsigned v=bits()&2047;return v==2047?0:int(v)+2500;}
    int ma()const{unsigned v=(bits()>>11)&4095;return v==4095?-32768:-int(v);}
    unsigned frames()const{return bits()>>23;}
    static Raw pack(uint32_t t,const Sample& s){
        unsigned v=s.mv>=2500 && s.mv<=4500?s.mv-2500:2047,a=s.ma<=0 && s.ma>=-4094?-s.ma:4095;
        uint32_t b=v|(a<<11)|(s.work.frames<<23);return {uint16_t(t),uint16_t(b),uint16_t(b>>16)};
    }
};
struct Stage {
    uint64_t uwMs=0;uint32_t tag=RunTag,id=0;
    uint16_t ms=0,frames=0,paints=0,bases=0,drawMs=0,reads=0,fixes=0,clears=0;
    int16_t skipped=0,reference=INT16_MIN;
    uint16_t messages=0,gpsFixes=0,firstFixSec=UINT16_MAX,queries=0;
    uint8_t index=0,sealed=0,n=0,cpu=0;Raw raw[13]{};uint16_t signature=0;
    void consume(uint32_t value){signature=uint16_t((signature*257u)^value^(value>>16));}
    bool valid()const{return tag==RunTag && id && index<Steps && n<=13 && sealed<=1 && ms<=Minute;}
    void record(const Row& r){
        auto fit=[](uint32_t x){return uint16_t(std::min(x,65535u));};uwMs=r.uwMs;ms=fit(r.ms);skipped=r.skipped;
        frames=fit(r.work.frames);paints=fit(r.work.paints);bases=fit(r.work.bases);drawMs=fit(r.work.drawMs);
        clears=fit(r.work.clears);reads=fit(r.reads);fixes=fit(r.fixes);
    }
    Row row()const{return {uwMs,ms,{frames,paints,clears,bases,drawMs},skipped,reads,fixes};}
    void add(uint32_t age,const Sample& s){if(n<13 && age<=Minute)raw[n++]=Raw::pack(age,s);}
};
static_assert(sizeof(Stage)<=128 && sizeof(Raw)==6);
// Keep the previous complete summary small enough to leave room for the eight ride slots.
struct Last {
    uint32_t tag=0,id=0;
    struct Entry {uint32_t mwMs;uint16_t ms;int16_t skipped;} rows[Steps]{};
    bool valid()const{
        if(tag!=RunTag || !id)return false;
        for(auto r:rows)if(r.skipped?bool(r.ms || r.mwMs):r.ms<MinMeasure || r.ms>Minute-Warm || r.mwMs>uint64_t(r.ms)*12000)return false;
        return true;
    }
    static Last from(const Result& r){
        Last s;s.tag=r.tag;s.id=r.id;
        for(unsigned i=0;i<Steps;++i){auto& a=r.rows[i];s.rows[i]={uint32_t((a.uwMs+500)/1000),uint16_t(a.ms),int16_t(a.skipped)};}return s;
    }
    void expand(Result& r)const{
        r={};r.tag=tag;r.id=id;for(unsigned i=0;i<Steps;++i){r.rows[i].uwMs=uint64_t(rows[i].mwMs)*1000;
            r.rows[i].ms=rows[i].ms;r.rows[i].skipped=rows[i].skipped;}
    }
};
struct Nap {uint32_t tag=SleepTag,id=0,boot=0,ms=0;int32_t before=-1,latest=-1;
    bool valid()const{return tag==SleepTag && id && before>=0 && before<65535 && latest>=0 && latest<65535 && ms<SleepMs+60000;}};
inline void stageKey(char (&key)[8],unsigned i){std::snprintf(key,sizeof(key),"p%02u",i);}
template<class Store> unsigned recover(Store& store,const Head& head,Result& dst){
    dst={};if(!head.valid())return 0;dst.id=head.id;
    for(unsigned i=0;i<Steps;++i){
        char key[8];stageKey(key,i);Stage s;
        if(!store.get(key,s) || s.id!=head.id || s.index!=i || !s.sealed || (!s.skipped && s.ms<MinMeasure))return i;
        dst.rows[i]=s.row();
    }
    dst.tag=RunTag;return Steps;
}
}
