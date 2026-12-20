// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_kinematics.hpp"

namespace ridebook {
// Spend part of a predicted time loss at a restriction. Integrate the
// clock derivative (symmetric ramps and an optional stand) exactly.
// The spatial profile keeps its speed limits and braking curve. The
// slope bounds the extra acceleration by slope * peak speed.
struct RunningRestriction {
    float start=0,ramp=0,hold=0,depth=0;
    bool fit(float normal,float lost,float peak,float acceleration,float percentile){
        if(!(normal>0 && lost>0 && peak>0 && acceleration>0) ||
           !std::isfinite(normal+lost+peak+acceleration))return false;
        float scale=peak/acceleration;
        ramp=std::min(scale,sqrtf(lost*scale));
        depth=ramp/scale;
        hold=std::max(0.f,lost-scale);
        auto free=normal+lost-2*ramp-hold;
        if(free<0)return false; // The distributed restriction fits this short leg.
        start=std::clamp(percentile,0.f,1.f)*free;
        return true;
    }
    struct Sample {float progress,rate;};
    Sample at(float t)const{
        auto x=t-start;
        if(x<=0)return {t,1};
        if(x<ramp){
            float d=depth*(x/ramp);
            return {t-.5f*d*x,1-d};
        }
        float lost=ramp*depth+hold;
        if(x<ramp+hold)return {start+.5f*ramp,0};
        // Subtract the hold boundary first. This keeps the first recovery
        // sample at or below ramp even after a long, rounded stand.
        float left=ramp-(x-(ramp+hold));
        if(left>0){
            float d=depth*(left/ramp);
            return {t-lost+.5f*d*left,1-d};
        }
        return {t-lost,1};
    }
};

// A latent interruption on a running trajectory. The percentile fixes
// its onset and release once. Each query integrates the same continuous
// clock from the last measurement. Time spent at a call stays on the
// platform clock; a new running episode cannot displace its departure.
struct EpisodeNoise {
    float onsetS=0,holdS=60,brake=.35f;
    bool enabled()const{
#if defined(ARDUINO_ARCH_ESP32) && !defined(H752_DARWIN_TRIAL) && !defined(H752_DEPARTURE_TRIAL)
        return false;
#else
        return onsetS>0 && holdS>0 && brake>0;
#endif
    }
    struct Draw {
        float onset=INFINITY,wait=0,brake=0;
        // Spend the delay once, including across intermediate timing
        // points. The clock joins the untouched speed at either end.
        float leg(float duration,float peak,RunningRestriction& clock){
            if(!std::isfinite(onset))return 0;
            if(!(onset<duration)){onset-=duration;return 0;}
            float start=onset;onset=INFINITY;
            if(!(peak>0 && brake>0))return 0;
            float ramp=peak/brake,available=duration-start;
            // A short remaining run can absorb only a partial reduction.
            // Match loss and acceleration continuously as space runs out.
            if(available<ramp){
                float scale=available/ramp;
                float depth=1-sqrtf(std::max(0.f,1-scale));
                clock={start,ramp*depth,0,depth};
            }else clock={start,ramp,wait*-expm1f(1-available/ramp),1};
            return clock.hold+clock.ramp*clock.depth;
        }
    };
    Draw draw(float u,float probability=1)const{
        if(!enabled() || !(probability>u && u>=0))return {};
        // A shared rank couples early braking with a longer restriction.
        // The lowest finite cell represents the open end of the tail.
        float p=std::max(u,.5f*MotionLaw::normal(1))/probability;
        if(p>=1)return {};
        return {-onsetS*log1pf(-p),-holdS*logf(p),brake};
    }
};
// Prior for an unidentified train. A dated service supplies its own clock.
inline constexpr EpisodeNoise searchCycle{900,60,.35f};
// Conditional on a disruption, with the run plan as the undisturbed path.
inline constexpr EpisodeNoise serviceCycle{90,60,.35f};
}
