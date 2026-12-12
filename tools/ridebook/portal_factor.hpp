// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_radio.hpp"

namespace ridebook {
// A likelihood on the existing trajectory. The map contains distances, and
// the receiver contains ticks. Only the caller knows how a train moves.
struct PortalFactor {
    static float alignment(const RailPortals& map,int line,const Forecast& a,const Forecast& b,bool complete,float& portal){
        if(!a.ok || !b.ok || a.platform || a.dir!=b.dir || (b.chain-a.chain)*a.dir<1)return 0;
        float mid=.5f*(a.chain+b.chain),best=0;
        auto consider=[&](RailPortals::Span s){
            if(s.kind!=RailPortals::Bore || map.at(line,s.lo-.1f).kind!=RailPortals::Open ||
               map.at(line,s.hi).kind!=RailPortals::Open)return;
            // Compare both ends with ONE bore. Partial darkness only requires the
            // exit to be ahead. Allow for the sampling interval and speed errors.
            float in=a.dir>0?s.lo:s.hi,out=a.dir>0?s.hi:s.lo;
            float dx=(a.chain-in)*a.dir/std::max(6.f,a.speed);
            float dy=(b.chain-out)*b.dir/std::max(6.f,b.speed);
            if(!complete)dy=std::max(0.f,dy);
            float width=10+std::min(16.f,.10f*(s.hi-s.lo)/std::max(6.f,a.speed));
            float z=(dx*dx+dy*dy)/(width*width);
            if(z<16){float value=expf(-.5f*z);if(value>best){best=value;portal=s.lo;}}
        };
        auto s=map.at(line,mid);
        if(s.kind==RailPortals::Open){consider(map.at(line,s.lo-.1f));consider(map.at(line,s.hi));}
        else consider(s);
        return best;
    }
    // Update P(progress | phase, train). The returned normaliser is
    // P(observation | phase, train) relative to a surface fade. The caller
    // uses it for both phase selection and train identification.
    template<class Path>
    static float update(MotionLaw& law,const Fade& e,const RailPortals& map,int line,Path path){
        float odds=e.zero>=2?64.f:e.dark>=2?9.f:3.f;
        if(!e.complete)odds=sqrtf(odds);
        float mass[MotionLaw::Cells],sum=0;
        for(int i=0;i<MotionLaw::Cells;++i){
            float z=.5f*(MotionLaw::z(i)+MotionLaw::z(i+1));
            auto a=path(e.entry,z),b=path(e.exit,z);
            float portal=-1;
            float likelihood=1+odds*alignment(map,line,a,b,e.complete,portal);
            mass[i]=law.mass(i)*likelihood;sum+=mass[i];
        }
        if(sum<=1.00001f)return 1;
        float acc=0;
        for(int i=0;i<MotionLaw::Cells;++i){acc+=mass[i];law.cdf[i+1]=acc/sum;}
        return sum;
    }
};
}
