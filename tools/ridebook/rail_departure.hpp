// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_kinematics.hpp"

namespace ridebook {
// Survival of the time left in a public stop at a random instant.
// Fit the knots with stop_survival.py. The continuation matches both the
// value and slope at the last knot. A long wait can always last longer.
inline float publicStop(float seconds){
    constexpr int minute[]={0,1,2,3,4,5,6,8,10,12,15,20,25,30};
    constexpr float s[]={1,.38423f,.16159f,.09386f,.06395f,.04687f,.03577f,
                         .02228f,.01480f,.01051f,.00691f,.00430f,.00310f,.00242f};
    constexpr int last=sizeof(s)/sizeof(*s)-1;
    static_assert(sizeof(minute)/sizeof(*minute)==last+1);
    float t=seconds/60;
    if(t>=minute[last]){
        constexpr float scale=2*s[last]*(minute[last]-minute[last-1])/(s[last-1]-s[last]);
        float z=1+(t-minute[last])/scale;
        return s[last]/(z*z);
    }
    int a=0,b=last;
    while(b-a>1){int m=(a+b)/2;if(t<minute[m])b=m;else a=m;}
    return s[a]+(s[b]-s[a])*(t-minute[a])/(minute[b]-minute[a]);
}

// Within the rail hypothesis, a stop can be public or unscheduled.
// Probability mixes that clock with ordinary receiver propagation.
// The mobility filter separately accounts for being off the train.
struct DepartureNoise {
    float probability=0,waitSeconds=300,cruise=18,slowMps=2,directionSeconds=30;
    float publicShare=0;
    float survival(float seconds)const{
        return (1-publicShare)*expf(-seconds/waitSeconds)+publicShare*publicStop(seconds);
    }
    float moving(float age,float seen=0)const{
        if(!publicShare)return probability*-expm1f(-age/waitSeconds);
        return probability*(1-survival(seen+age)/survival(seen));
    }
    float reverse(float age,float speed)const{
        return .5f*expf(-speed*speed/(slowMps*slowMps))*-expm1f(-age/directionSeconds);
    }
    // A higher position quantile leaves sooner. Condition the two
    // clocks on observed waiting. A long wait can precede boarding.
    float wait(float u,float seen=0)const{
        if(!(probability>0 && u>1-probability))return INFINITY;
        if(u>=1)return 0;
        if(!publicShare)return -waitSeconds*log1pf((u-1)/probability);
        float target=(1+(u-1)/probability)*survival(seen);
        if(!(target>0))return INFINITY;
        float lo=0,hi=waitSeconds;
        while(survival(seen+hi)>target){lo=hi;hi*=2;}
        for(int i=0;i<17;++i){
            float mid=(lo+hi)*.5f;
            if(survival(seen+mid)>target)lo=mid;else hi=mid;
        }
        return hi;
    }
    LegSpeed::Point progress(float seconds,float speed)const{
        if(!(seconds>0))return {};
        float v=std::max(0.f,cruise-speed);
        float ramp=std::min(seconds,v/TrainRates::Power);
        float scale=expf(-speed*speed/(slowMps*slowMps));
        return {scale*(seconds-.5f*ramp)*ramp*TrainRates::Power,scale*ramp*TrainRates::Power};
    }
    LegSpeed::Point extra(float age,float speed,float u)const{return progress(age-wait(u),speed);}
};
constexpr DepartureNoise departureTrial(){
    DepartureNoise n{.8f};n.publicShare=.5f;return n;
}

// Invert once per observed stand or tuning change. New display times
// and competing rails share these waits. Only the acceleration varies.
struct DepartureClock {
    float seen=-1,p=0,share=0,scale=0,wait[MotionLaw::Cells+1]{};
    void prepare(const DepartureNoise& n,float seconds){
        if(seconds==seen && p==n.probability && share==n.publicShare && scale==n.waitSeconds)return;
        seen=seconds;p=n.probability;share=n.publicShare;scale=n.waitSeconds;
        for(int i=0;i<=MotionLaw::Cells;++i)wait[i]=n.wait(MotionLaw::normal(i),seconds);
    }
};
}
