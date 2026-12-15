// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_assist.h"
#include "../../../tools/ridebook/gps_forecast.hpp"
#include <atomic>

namespace badge::phone {
// Single producer in Bluedroid. The application reads only a sealed page.
// A disconnect, bad record or interrupted download leaves the active page alone.
class ForecastInbox {
    using Frame=ridebook::pixel::PredictedGps;
    using Page=ridebook::pixel::ForecastPage;
    Page page;
    Frame fragment;
    unsigned remaining=0,part=0;
    uint32_t utc=0;
    std::atomic<bool> sealed{false};
    bool accepted=false;
    bool append(const Frame& r){
        if(!remaining || !page.add(r,utc)){remaining=0;return false;}
        if(!--remaining)sealed=true;
        return true;
    }
public:
    void reset(){sealed=false;accepted=false;remaining=part=0;utc=0;page.mask=0;page.reference=0;}
    bool write(const Request& req,const uint8_t* p,unsigned n){
        if(!req.forecast || sealed || n<5 || u32(p+1)!=req.id)return false;
        if(*p==0x2c){
            if(n!=14 || utc || !p[13] || p[13]>32 || !PcfClock::valid(u32(p+5)) || !PcfClock::valid(u32(p+9)))return false;
            page.start=u32(p+5);utc=u32(p+9);remaining=p[13];
            return utc>=page.start && utc-page.start<Frame::Week;
        }
        if(!remaining)return false;
        if(*p==0x33){
            if(part || (n!=87 && n!=169) || (n==169 && remaining<2))return false;
            for(unsigned i=5;i<n;i+=sizeof(Frame)){
                memcpy(fragment.bytes,p+i,sizeof(Frame));
                if(!append(fragment))return false;
            }
            return true;
        }
        if(*p!=0x2d+part || n!=(part==5?12:20))return false;
        memcpy(fragment.bytes+15*part,p+5,n-5);
        if(++part<6)return true;
        part=0;return append(fragment);
    }
    bool publish(Page& current){
        if(accepted || !sealed)return false;
        accepted=true;
        if(!page.intact() || !page.newerThan(current))return false;
        current=page;
        return true;
    }
};
}
