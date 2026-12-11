// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
namespace badge {
// Three distinct, recent 3D GGA epochs. Keep orthometric height separate from the position-only parser.
class Altimeter {
    float z[3]{},vdop=0,filtered=NAN,sigma=0;unsigned n=0,idx=0;
    uint32_t gsaAt=0,sampleAt=0,lastTod=0;bool three=false;
public:
    void geometry(int dim,float vertical,uint32_t now){
        three=dim==3 && vertical>0 && vertical<=6;vdop=vertical;gsaAt=now;
    }
    void sample(float metres,uint32_t tod,uint32_t now){
        if(!three || now-gsaAt>3500 || !std::isfinite(metres) || metres< -500 || metres>9000)return;
        if(now-sampleAt>6500){n=idx=0;filtered=NAN;}
        uint32_t step=(86400000u+tod-lastTod)%86400000u;
        if(n && (!step || step>43200000))return;
        if(n && step>6500){n=idx=0;filtered=NAN;}
        sampleAt=now;lastTod=tod;z[idx]=metres;idx=(idx+1)%3;if(n<3)++n;
        if(n<3)return;
        float a[3]={z[0],z[1],z[2]};std::sort(a,a+3);
        // Allow one bad altitude. Require two compatible readings for acquisition.
        if(std::min(a[1]-a[0],a[2]-a[1])>25){filtered=NAN;return;}
        float k=std::min(1.f,step/(2000.f+step));
        filtered=std::isfinite(filtered)?filtered+k*(a[1]-filtered):a[1];sigma=std::max(7.f,5.f*vdop);
    }
    float measured(uint32_t now)const{return n==3 && three && now-gsaAt<=3500 && now-sampleAt<=3500?filtered:NAN;}
    void format(char (&out)[8],uint32_t now,float route)const{
        float h=measured(now);bool estimated=!std::isfinite(h);out[0]='\0';
        if(estimated){if(!std::isfinite(route))return;h=route;}
        else if(std::isfinite(route) && fabsf(h-route)<=std::max(35.f,3*sigma)){
            // Both vertical datums refer to sea level. Round to five metres; small datum differences fit one step.
            float v=sigma*sigma;h+=std::min(.45f,v/(v+12*12))*(route-h);
        }
        int m=5*int(std::lround(h/5));std::snprintf(out,sizeof(out),estimated?"~%dm":"%dm",std::clamp(m,-500,9000));
    }
};
}
