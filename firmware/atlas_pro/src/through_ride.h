// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "field_trips.h"
#include "through_index.h"
#include "../../../tools/ridebook/rail_fusion.hpp"

namespace badge::through {
constexpr unsigned Days=sizeof(Dates)/sizeof(*Dates),Width=7;
inline unsigned day(uint32_t date){
    unsigned d=0;while(d<Days && Dates[d]!=date)++d;
    return d;
}
inline bool edition(int line,const ridebook::Timetable& tt){
    return unsigned(line)<sizeof(Checksums)/sizeof(*Checksums) && tt.checksum==Checksums[line];
}
class Index {
    struct Drop {void operator()(uint8_t* p)const{free(p);}};
    std::unique_ptr<uint8_t,Drop> data;
public:
    bool open(){
        if(data)return true;
        constexpr unsigned size=EdgeBytes+CallBytes;
        static_assert(EdgeBytes%Width==0 && Days<=7);
        std::unique_ptr<uint8_t,Drop> mem(static_cast<uint8_t*>(ps_malloc(size)));
        if(!mem || tinfl_decompress_mem_to_mem(mem.get(),size,Data,sizeof(Data),TINFL_FLAG_PARSE_ZLIB_HEADER)!=size)return false;
        auto p=mem.get();
        for(unsigned i=Width;i<EdgeBytes;++i)p[i]+=p[i-Width];
        data=std::move(mem);return true;
    }
    template<class Visit> void each(unsigned code,unsigned d,Visit visit)const{
        if(!data || d>=Days)return;
        auto base=data.get();
        unsigned l=0,h=EdgeBytes/Width;
        while(l<h){
            unsigned m=(l+h)/2;
            if(val<uint16_t>(base+Width*m)<code)l=m+1;else h=m;
        }
        for(auto p=base+Width*l;p<base+EdgeBytes && val<uint16_t>(p)==code;p+=Width){
            unsigned shift=p[6]>>7,off=val<uint16_t>(p+4);
            if(!(p[6]&(1u<<d)) || d+shift>=Days || off>=CallBytes)continue;
            auto list=base+EdgeBytes+off;
            if(*list && off+1+8*unsigned(*list)<=CallBytes)visit(val<uint16_t>(p+2),shift,list);
        }
    }
};

// Searches and map handovers share one expanded copy in PSRAM.
inline Index links;

// A pin from the train list has no chosen destination. At a coupling
// follow a unique continuation supported by the measured outbound line.
inline ridebook::RunKey observed(int line,ridebook::RunKey key,int target,
                                 const ridebook::Timetable& next,ridebook::Position p){
    ridebook::RunKey result;
    if(!links.open())return result;
    unsigned d=day(key.date),count=0;
    links.each(line*2048+key.run,d,[&](uint16_t dest,unsigned shift,const uint8_t*){
        if(int(dest>>11)!=target)return;
        ridebook::RunKey candidate{int(dest&2047),Dates[d+shift]};
        if(next.plan(candidate).at(p,0,true).phase!=ridebook::Phase::Unknown){
            result=candidate;++count;
        }
    });
    return count==1?result:ridebook::RunKey{};
}

// Hand off the pin and its clock. A real location can establish the new
// section. In a receiver gap wait for the posterior to reach the cut.
inline bool advance(FieldTrips& fields,ridebook::Timetable& tt,ridebook::RideSession& ride,
                    const ridebook::RailEstimate* estimate,int line=-1,ridebook::Position fix={}){
    auto h=ride.hint;auto& route=h.onward;
    if(!ride.fromCall() || !route.n || h.line!=fields.active() || !edition(h.line,tt))return false;
    auto old=tt.plan(h.key);
    if(!old.n || h.end+1!=old.n)return false;
    unsigned target=route.run[0],d=day(h.key.date)+(route.midnight&1);
    if(d>=Days)return false;
    if(estimate){
        auto& f=estimate->point;
        if(!f.ok || !f.platform || f.next!=int(h.end) || f.atStation!=old.stop(h.end).id ||
           fabsf(f.chain-old.stop(h.end).chain)>65)return false;
        line=target>>11;
    }else if(line!=int(target>>11))return false;
    FieldTrips::Table candidate;
    if(!fields.inspect(line,candidate,nullptr,0) || !edition(line,candidate.tt))return false;
    ridebook::RunKey key{int(target&2047),Dates[d]};
    auto next=candidate.tt.plan(key);
    if(next.n<2 || next.dep(0)<old.publishedArr(h.end) ||
       (!estimate && next.at(fix,0,true).phase==ridebook::Phase::Unknown))return false;
    // Keep the rider's bounded delay in a timetable-only gap. With a
    // measured approach, propagate the estimated delay and clock spread.
    if(estimate && !estimate->scheduleOnly){
        int lag=std::max(0,estimate->point.delay);
        int width=std::max(1,int(lroundf(2*estimate->clockSpread)));
        h.delay={std::max(0,lag-width),lag,lag+width+1,.5f};h.lag=lag;
    }
    --route.n;route.midnight>>=1;
    for(unsigned i=0;i<route.n;++i)route.run[i]=route.run[i+1];
    h.key=key;h.line=line;h.board=h.call=0;h.end=route.n?next.n-1:route.end;
    if(!h.end || h.end>=next.n)return false;
    h.relation=ridebook::Relation::Here;h.observed=0;
    candidate.tt.otherName=tt.otherName;
    fields.use(line,std::move(candidate),tt);ride.continueOn(key,h);
    return true;
}
}
