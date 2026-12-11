// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ridebook {
struct StationEvidence {
    static constexpr uint32_t MaxGap=6500, Settle=16000;
    bool located=false, settled=false;
    uint32_t span=0; // continuous, tightly clustered raw positions at this place
};
class StationStill {
    uint32_t id=0,first=0,last=0;
    float xmin=0,xmax=0,ymin=0,ymax=0;
    unsigned samples=0,witnesses=0;
public:
    StationEvidence observe(uint32_t now,uint32_t station,float x,float y,float sigma,float kmh){
        bool located=std::isfinite(x) && std::isfinite(y) && sigma>=0 && sigma<=60;
        if(!located || !station || sigma>25 || kmh>=5){id=0;return {located,false,0};}
        if(id!=station || now-last>StationEvidence::MaxGap){id=0;}
        if(id){
            float dx=std::max(xmax,x)-std::min(xmin,x),dy=std::max(ymax,y)-std::min(ymin,y);
            if(dx*dx+dy*dy>14.f*14.f)id=0;
        }
        if(!id){id=station;first=now;xmin=xmax=x;ymin=ymax=y;samples=witnesses=0;}
        xmin=std::min(x,xmin);xmax=std::max(x,xmax);ymin=std::min(y,ymin);ymax=std::max(y,ymax);
        if(!samples || now!=last){
            // A stream of measured rolling speeds takes priority over an unchanged coordinate.
            if(samples>=32){samples/=2;witnesses/=2;}
            ++samples;witnesses+=!std::isfinite(kmh) || kmh<=2;
        }
        last=now;uint32_t span=now-first;
        return {true,span>=StationEvidence::Settle && samples>=4 && 2*witnesses>=samples,span};
    }
};
}
