// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_display.h"

namespace badge {
// Phases of one service can have the same track and distance origin.
// Only those cells can be added directly. Keep distinct graph hypotheses
// on separate axes, including when both use zero for their predicted position.
struct BandProfiles {
    unsigned count=1;
    uint8_t first[field::BeamSize]{},group[field::BeamSize]{};
    BandProfiles()=default;
    BandProfiles(const ridebook::PositionDensity& d,const MapAxes* axes){
        if(!axes || !axes->trace)return;
        for(unsigned j=1;j<d.n;++j){
            auto a=axes->origin[j];
            unsigned k=0;
            for(;k<count;++k){
                auto b=axes->origin[first[k]];
                if(a.id==b.id && a.s==b.s && a.dir==b.dir)break;
            }
            if(k==count)first[count++]=j;
            group[j]=k;
        }
    }
    unsigned lane(unsigned j)const{return count==1?0:group[j];}
    float mass(const ridebook::PositionDensity& d,unsigned k,float lo,float hi,bool atom=false)const{
        if(count==1)return atom?d.atom(lo):d.probability(lo,hi);
        float sum=0;
        for(unsigned j=first[k];j<d.n;++j)if(group[j]==k){
            auto& p=d.paths[j];
            if(hi>=p.low && lo<=p.high)sum+=p.mass*(p.below(hi,atom)-p.below(lo));
        }
        return sum/d.total;
    }
};

// The same amplitude transfer for the profile and both ribbon flanks.
// A square root preserves visible approaches beside a dwell but keeps
// tiny alternatives below one pixel after rounding.
inline float bandHeight(float relative){return sqrtf(std::clamp(relative,0.f,1.f));}
inline int ribbonWidth(float relative){return int(lroundf(17*bandHeight(relative)));}
}
