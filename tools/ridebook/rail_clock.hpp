// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_belief.hpp"

namespace ridebook {
// A dated train has a persistent delay and a likelihood of the observations
// so far. The picker uses the normaliser of the same update that estimates
// the clock for the rail trajectory. Times and standard deviations are in s.
struct DelayState {
    float seconds=0,variance=0,logEvidence=0;
    uint32_t at=0;
    static constexpr float Drift=1.f; // s² of delay per second
    void observation(uint32_t t,float z,float noise,bool interval=false,float hi=0,float radius=0){
        if(!t || (at && t<=at))return;
        if(interval)z=std::clamp(at?seconds:0.f,z,hi);
        if(!at){
            // Introduce the timetable prior once. The small broad component
            // keeps disrupted services available for a later observation.
            logEvidence=logf(std::max(.0001f,SchedulePrior::overlap(z,radius)));
            seconds=z;variance=noise*noise;at=t;return;
        }
        float pred=variance+Drift*(t-at),err=z-seconds;
        float narrow=pred+noise*noise,wide=narrow+600.f*600.f;
        // A 2% broad error channel allows an isolated bad interpolation.
        // Integrate over those two cases before reducing to one Gaussian.
        auto likelihood=[&](float v){return expf(-.5f*err*err/v)/sqrtf(v);};
        float a=.98f*likelihood(narrow),b=.02f*likelihood(wide);
        float evidence=std::max(1.e-30f,a+b);
        // Compare with a common reference density of 1/(60 sqrt(2 pi)).
        logEvidence+=logf(60*evidence);
        float p=a/evidence,ka=pred/narrow,kb=pred/wide,k=kb+p*(ka-kb);
        float between=(ka-kb)*err;
        seconds+=k*err;
        variance=pred*(1-k)+p*(1-p)*between*between;
        at=t;
    }
    void position(const RunPlan& q,Position p){
        auto x=q.at(p);
        if(x.phase==Phase::Between){
            float noise=std::clamp(.10f*(x.upper-x.lower),25.f,180.f);
            observation(p.utc,float(x.seconds),hypotf(noise,x.radius),false,0,x.radius);
        }else if(x.phase==Phase::Platform){
            for(unsigned j=0;j<q.n;++j)if(q.stop(j).id==x.toward && !(q.flags(j)&1)){
                observation(p.utc,float(int64_t(p.utc)-q.dep(j)),35,true,float(int64_t(p.utc)-q.arr(j)));
                break;
            }
        }
    }
    // Replay the retained observations in timestamp order. A timed visit
    // takes priority over a position from the same receiver epoch.
    void fit(const RunPlan& q,const Evidence& events,const Trail& trail,Position last){
        *this={};unsigned i=0,j=0;
        while(i<events.n || j<trail.n){
            if(i<events.n && (j==trail.n || events.items[i].utc<=trail.points[j].utc)){
                auto e=events.items[i++];int k=q.eventCall(e);
                if(k>=0 && (!last.utc || e.utc<=last.utc)){
                    auto clock=e.departure?q.dep(k):q.arr(k);
                    observation(e.utc,float(int64_t(e.utc)-clock),12);
                }
            }else{
                auto p=trail.points[j++];
                if(!last.utc || p.utc<last.utc)position(q,p);
            }
        }
        if(last.utc){
            position(q,last);
            // A fix far beyond a platform before departure is evidence
            // against this train, as well as against its waiting phase.
            auto phase=departureBelief(q,last,last.mps,last.spread,paceOrigin(trail,last),last.stationOnly,&events);
            logEvidence+=logf(phase.evidence);
        }
    }
    int score()const{return at?int(lroundf(-600*logEvidence)):INT32_MAX;}
};
}
