// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstring>
#include "../../../tools/ridebook/sky_arc.hpp"

namespace badge {
// Passive experiment. Compare the previous sky forecast with the next reported angles, before updating it.
// A held NAV-SOL position can describe the receiver's sky model. It is never a location measurement here.
class SkySurvey {
    ridebook::sky::Sky gps;
    ridebook::sky::Site site{0,0};
    uint32_t previous=0,badgeAt=0,origin=0,siteAt=0;
    bool started=false,located=false;
    float lon=0,lat=0;
    void clock(uint32_t ms,uint32_t rx){
        int64_t gap=uint32_t(ms-badgeAt),step=uint32_t(rx-previous);
        if(!started || gap>2100000 || step>gap+5000 || gap>step+5000 || rx<previous){
            if(started)++breaks;
            gps.clear();origin=rx;located=false;started=true;
        }
        previous=rx;badgeAt=ms;
    }
public:
    uint32_t bearings=0,updates=0,compared=0,within5=0,breaks=0;
    void solution(uint32_t ms,const uint8_t* p,unsigned n){
        if(n!=72 || p[4]>8)return;
        uint32_t rx;memcpy(&rx,p,4);clock(ms,rx);
        if(!p[4])return;
        double xyz[3];memcpy(xyz,p+24,sizeof(xyz));
        float x=xyz[0],y=xyz[1],z=xyz[2],r=hypotf(x,y),norm=hypotf(r,z);
        if(!(norm>6100000 && norm<6600000))return;
        lon=atan2f(y,x)/ridebook::sky::Rad;lat=atan2f(z,r*.99330562f)/ridebook::sky::Rad;
        site=ridebook::sky::Site(lon,lat);
        siteAt=rx;located=true;
    }
    bool reference(uint32_t ms,float& x,float& y)const{
        if(!located || ms-badgeAt>180000 || previous-siteAt>300000-(ms-badgeAt))return false;
        x=(lon-9.f)*(111320.f*.68072087f);y=(lat-47.1f)*111132.f;return true;
    }
    bool forecast(uint32_t ms,unsigned sv,const ridebook::sky::Site& observer,ridebook::sky::Bearing& b)const{
        if(!started || ms-badgeAt>180000)return false;
        return gps.predict(sv,(previous-origin+(ms-badgeAt))/1000,observer,b);
    }
    void channels(uint32_t ms,const uint8_t* p,unsigned n){
        if(n<8 || p[4]>32 || p[5]>p[4] || n!=8u+12*p[4] || p[6]!=0)return;
        uint32_t rx;memcpy(&rx,p,4);clock(ms,rx);
        if(!located || rx-siteAt>300000)return;
        uint8_t seen[33]{};
        for(unsigned i=0;i<p[4];++i){unsigned sv=p[9+i*12];if(sv<=32)++seen[sv];}
        uint32_t t=(rx-origin)/1000;
        for(unsigned i=0;i<p[4];++i){
            auto s=p+8+i*12;unsigned sv=s[1],el=s[5],az=s[6]+256u*s[7],orbit=s[2]&0xd0;
            if(!sv || sv>32 || seen[sv]!=1 || !el || el>90 || az>360 || (orbit!=0x40 && orbit!=0xc0))continue;
            ++bearings;ridebook::sky::Bearing prior;
            if(gps.predict(sv,t,site,prior)){
                ++compared;
                float a=prior.el*ridebook::sky::Rad,b=el*ridebook::sky::Rad;
                float agree=sinf(a)*sinf(b)+cosf(a)*cosf(b)*cosf((prior.az-az)*ridebook::sky::Rad);
                within5+=agree>=.996194698f;
            }
            updates+=gps.observe(sv,t,site,az,el,s[2]);
        }
    }
};
} // namespace badge
