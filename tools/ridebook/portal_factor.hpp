// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_radio.hpp"

namespace ridebook {
// Integrate the uniform position cell convolved with a uniform error
// in the portal location and the time of the receiver's sky survey.
struct PortalFactor {
    float cover=0,surface=0;
    static PortalFactor exposure(const RailPortals& map,int line,float left,float right,float radius){
        float lo=std::min(left,right)-radius,hi=std::max(left,right)+radius;
        auto at=[&](float x){
            float d=std::min(x-lo,hi-x);
            if(d<=0)return x<=lo?0.f:1.f;
            float a=std::max(fabsf(right-left),2*radius),b=hi-lo-a;
            float p=d<b?.5f*d*d/(a*b):(d-.5f*b)/a;
            return x-lo<hi-x?p:1-p;
        };
        PortalFactor p;
        for(float x=std::max(0.f,lo);x<hi;){
            auto s=map.at(line,x);if(!(s.hi>x))break;
            float fraction=at(s.hi)-at(s.lo);
            if(s.kind==RailPortals::Bore)p.cover+=fraction;
            if(s.kind==RailPortals::Open)p.surface+=fraction;
            x=s.hi;
        }
        return p;
    }
    // Project every edge of the same travel-ordered cells as the map.
    // Successive observations weight entire paths, including both portal
    // times, short open gaps and any number of consecutive tunnels.
    template<class Path>
    static float update(MotionPosterior& law,ReceptionLaw& rx,float keep,
                        const RadioSample& e,const RailPortals& map,int line,Path path){
        // A shielded antenna can give a tunnel-like report anywhere.
        // Marginalise this two-state Markov chain inside each trajectory:
        // weak signals on open track increase P(shielded | that path).
        // A clear patch makes the next fade informative again.
        const float screened=e.likelihood(1,0);
        auto predict=[&](int i,float responsive){
            float prior=e.screening+(rx.shielded[i]-e.screening)*keep;
            float joint=prior*screened;
            float marginal=joint+(1-prior)*responsive;
            rx.shielded[i]=joint/marginal;
            return marginal;
        };
        // Same receiver process for the neutral reference so absent
        // portal coverage contributes a likelihood ratio of one.
        float reference=predict(MotionLaw::Cells,1);
        float likelihood[MotionLaw::Cells];
        auto a=path(MotionLaw::z(0));
        for(int i=0;i<MotionLaw::Cells;++i){
            auto b=path(MotionLaw::z(i+1));
            if(a.ok && b.ok && (b.chain-a.chain)*a.dir<0)b.chain=a.chain;
            auto p=a.ok && b.ok?exposure(map,line,a.chain,b.chain,e.portalM+.5f*e.surveySeconds*(a.speed+b.speed)):PortalFactor{};
            likelihood[i]=predict(i,e.likelihood(p.cover,p.surface))/reference;
            a=b;
        }
        return law.condition(likelihood);
    }
};
}
