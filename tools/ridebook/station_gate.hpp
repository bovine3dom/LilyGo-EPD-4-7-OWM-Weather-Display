// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
namespace ridebook {
struct Anchor {uint32_t id;float chain,east,north;};
// The point and chainage must come from this receiver epoch. The wide camera and motion predictor do not enter here.
class StationGate {
    uint32_t current=0;
public:
    uint32_t locate(const Anchor* a,size_t n,float chain,float east,float north,float sigma){
        if(!std::isfinite(chain) || !std::isfinite(east) || !std::isfinite(north) || !(sigma>=0 && std::isfinite(sigma)))
            return current=0;
        uint32_t choice=0;bool conflict=false;
        for(size_t i=0;i<n;++i){
            bool held=a[i].id==current;float s=std::fabs(chain-a[i].chain);
            float dx=east-a[i].east,dy=north-a[i].north,rad=(held?320.f:250.f)+std::min(sigma,35.f);
            if(s>(held?315.f:225.f) || dx*dx+dy*dy+2*sigma*sigma>rad*rad)continue;
            if(choice && choice!=a[i].id)conflict=true;
            choice=a[i].id;
        }
        // A boundary or a pair of overlapping footprints can supply motion, but cannot attribute a stop.
        return current=conflict?0:choice;
    }
};
}
