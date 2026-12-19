// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
#include <algorithm>
#include <cstring>

namespace badge::phone {
struct Sky {
    struct Ray {uint8_t az,el,cn;};
    Ray rays[128];
    unsigned n=0,seen=0,good=0,gl=0;
    uint32_t at=0;
};

// A complete empty survey is evidence too. Store exactly what the radio
// and skyline likelihoods receive, including the untracked directions.
struct SurveyPart {
    static constexpr unsigned Rays=13;
    uint32_t request,at,boot,delivered;
    uint8_t n,gl,index,flags;
    Sky::Ray rays[Rays];
    static_assert(sizeof(Sky::Ray)==3 && offsetof(FlightRow,x)+sizeof(rays)<=offsetof(FlightRow,kind));
    static unsigned size(unsigned n){return std::max(1u,(n+Rays-1)/Rays);}
    static unsigned length(unsigned n,unsigned index){return std::min(Rays,n-index*Rays);}
    template<class Emit> static void write(uint32_t boot,uint32_t now,uint32_t request,const Sky& s,bool terrain,Emit emit){
        if(s.n>128 || s.gl>s.n)return;
        FlightRow r;r.boot=boot;r.ms=now;r.kind=FlightRow::PhoneSky;
        r.tod=request;r.date=s.at;r.station=s.gl;r.listed=s.n;r.groups=size(s.n);r.flags=terrain?3:1;
        for(unsigned i=0;i<r.groups;++i){
            r.sigma=i;
            auto p=reinterpret_cast<uint8_t*>(&r)+offsetof(FlightRow,x);
            memset(p,0,sizeof(rays));
            memcpy(p,s.rays+i*Rays,length(s.n,i)*sizeof(Sky::Ray));
            emit(r);
        }
    }
    bool decode(const FlightRow& r){
        if(r.kind!=FlightRow::PhoneSky || (r.flags!=1 && r.flags!=3) || r.listed>128 ||
           r.station>r.listed || r.groups!=size(r.listed) || r.sigma>=r.groups || r.ms-r.date>INT32_MAX)return false;
        boot=r.boot;delivered=r.ms;request=r.tod;at=r.date;n=r.listed;gl=r.station;index=r.sigma;flags=r.flags;
        memcpy(rays,reinterpret_cast<const uint8_t*>(&r)+offsetof(FlightRow,x),sizeof(rays));
        return true;
    }
};
// One assembler per playback, across file and queue boundaries. Never
// manufacture a zero count from a lost fragment.
struct SurveyBuffer {
    Sky sky;
    uint32_t request=0,boot=0,delivered=0;
    unsigned next=0,flags=0;
    bool take(const SurveyPart& part){
        if(!part.index){
            sky.at=part.at;sky.gl=part.gl;sky.n=part.n;sky.seen=sky.good=0;
            next=0;request=part.request;flags=part.flags;boot=part.boot;delivered=part.delivered;
        }
        if(part.index!=next || part.request!=request || part.at!=sky.at || part.gl!=sky.gl ||
           part.n!=sky.n || part.flags!=flags || part.boot!=boot || part.delivered!=delivered){
            next=0;return false;
        }
        for(unsigned i=0;i<SurveyPart::length(part.n,next);++i){
            auto r=part.rays[i];
            sky.rays[next*SurveyPart::Rays+i]=r;
            sky.seen+=r.cn>0;sky.good+=r.cn>=25;
        }
        if(++next<SurveyPart::size(part.n))return false;
        next=0;return sky.gl<=sky.seen;
    }
    bool terrain()const{return flags&2;}
};
}
