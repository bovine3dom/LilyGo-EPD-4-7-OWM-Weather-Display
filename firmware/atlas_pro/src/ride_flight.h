// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/ride_record.hpp"
#include <cstddef>
#include "../../../tools/field_atlas/motion_quality.hpp"
namespace badge {
struct FlightRow {
    // Reserve a wide forecast and a full receiver survey at the flush threshold.
    static constexpr unsigned BatchRows=464;
    static constexpr uint8_t Forecast=24,Points=25,Provider=26,Codes=27,Channel=28,AssistDecision=29,PhoneSky=30;
    static constexpr uint8_t Search=31,Offers=32,Window=33,Odds=34,Roster=35,PhoneWindow=36,Rolling=37;
    bool audit()const{return kind>=Search && kind<=Roster;}
    bool derived()const{return kind==Forecast || kind==Points || audit();}
    uint32_t tag=0x31474c52,boot=0,ms=0,utc=0,tod=UINT32_MAX,date=0,station=0;
    int32_t x=INT32_MIN,y=INT32_MIN,chain=-1,prior=-1;uint32_t age=UINT32_MAX;
    int16_t speed=-1,planned=-1,predicted=-1,course=-1,delay=INT16_MIN;uint16_t run=65535,candidates=0,spread=65535;
    int8_t line=-1,quality=-1,signal=-1,good=-1,used=-1,fourth=-1;uint8_t kind=0,flags=0,sigma=255,groups=0,listed=255,view=0;
    uint32_t crc=0;
    // SD phone fixes have no route projection. Flag bit 2 assigns
    // the unused chainage to the two receiver errors. Keep it negative
    // so old readers still recognise an unprojected measurement.
    void motionQuality(field::MotionQuality q){
        if(kind!=1 || !(flags&64) || chain!=-1 || !q.present())return;
        flags|=4;
        chain=-1-int32_t(q.speed+(q.bearing<<8));
    }
    field::MotionQuality motionQuality()const{
        if(kind!=1 || (flags&68)!=68 || chain>=-1 || chain< -65536)return {};
        unsigned packed=-1-chain;
        return {uint8_t(packed),uint8_t(packed>>8)};
    }
};
static_assert(sizeof(FlightRow)==80 && offsetof(FlightRow,crc)==76);
// IO points only at the inactive, explicitly checked firmware slot. No erase operation exists.
template<class IO> struct FlightLog {
    static constexpr unsigned Size=0x640000,Start=0x240000,Data=Start+4096,Capacity=(Size-Data)/sizeof(FlightRow);
    IO io;unsigned next=0;bool enabled=false;
    static bool empty(const uint8_t* b,unsigned n){for(unsigned i=0;i<n;++i)if(b[i]!=255)return false;return true;}
    bool blank(unsigned start,unsigned len){uint8_t buf[512];while(len){unsigned n=std::min<unsigned>(sizeof(buf),len);
        if(!io.read(start,buf,n) || !empty(buf,n))return false;
        start+=n;len-=n;}return true;}
    static FlightRow header(){FlightRow h;h.tag=0x31475244;h.kind=1;h.boot=Start;h.ms=Data;h.utc=Size;h.tod=sizeof(h);h.crc=ridebook::record_crc((uint8_t*)&h,sizeof(h)-4);return h;}
    bool resume(){enabled=false;auto h=header();FlightRow r;if(!io.safe() || !blank(0,4096) || !io.read(Start,&r,sizeof(r)) || memcmp(&h,&r,sizeof(h)))return false;
        unsigned l=0,u=Capacity;while(l<u){unsigned m=(l+u)/2;if(!io.read(Data+m*sizeof(r),&r,sizeof(r)))return false;
            if(empty((uint8_t*)&r,sizeof(r)))u=m;else l=m+1;}next=l;enabled=true;return true;}
    bool arm(){if(resume())return true;if(!io.safe() || !blank(0,Size))return false;auto h=header();return io.write(Start,&h,sizeof(h)) && resume();}
    bool room(unsigned n,unsigned reserve=0)const{return enabled && next<=Capacity && reserve<=Capacity-next && n<=Capacity-next-reserve;}
    bool add(FlightRow r){if(!room(1))return false;
        auto off=Data+next*sizeof(r);r.crc=ridebook::record_crc((uint8_t*)&r,sizeof(r)-4);
        if(!blank(off,sizeof(r)) || !io.write(off,&r,sizeof(r))){enabled=false;return false;}++next;return true;}
};
}
