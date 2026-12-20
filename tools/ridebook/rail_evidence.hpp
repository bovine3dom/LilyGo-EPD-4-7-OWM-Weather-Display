// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "../field_atlas/motion_quality.hpp"

namespace ridebook {
// Anchor-independent calibration. Distances and times use metres and seconds.
// A response is specified by its two limiting values and half-response scale.
struct Response {
    float near=1,far=1,half=1;
    float operator()(float x)const{
        if(near==far || !std::isfinite(x))return near;
        float z=x/half;
        return far+(near-far)/(1+z*z);
    }
};

// State of a possible stand. Only observed GPS epochs advance the filter.
// This is separate from the trip log, which requires an observed station visit.
struct StandNoise {
    float stationary=.08f, persistence=180, correlation=3;
    float slowOdds=18, speed=1.5f, dispersion=15, exitSpeed=5;
    field::MotionCalibration motion{};
};
struct StandFilter {
    uint32_t last=0;
    float x=0,y=0,variance=0,probability=0,seconds=0;
    void observe(uint32_t utc,float v,float east,float north,float sigma,const StandNoise& n={},field::MotionQuality quality={}){
        if(utc<=last || !(v>=0 && std::isfinite(v)) || !std::isfinite(east) || !std::isfinite(north) ||
           !(sigma>=0 && std::isfinite(sigma)))return;
        float dt=utc-last,stay=0,enter=n.stationary,move=1-enter;
        if(last){
            // Competing histories: same stand, newly stationary, moving.
            // A long gap alone cannot add evidence of a long wait. Compare
            // the displacement under a narrow and a diffusing position law.
            float survive=expf(-dt/n.persistence);
            stay=probability*survive;
            enter=n.stationary*(1-survive);
            move=1-stay-enter;
            float dx=x-east,dy=y-north,d2=dx*dx+dy*dy;
            float fixed=variance+sigma*sigma+n.dispersion*n.dispersion;
            float travel=n.exitSpeed*dt/(1+dt/n.persistence);
            float mobile=fixed+travel*travel;
            float ratio=(1+d2/mobile)/(1+d2/fixed);
            stay*=mobile/fixed*ratio*ratio;
        }
        float continuation=stay/(stay+enter);
        seconds=continuation*(seconds+dt);
        // Moment-match the origin of the stand. Keep the repeated-fix
        // uncertainty instead of treating adjacent positions as independent.
        x=east+continuation*(x-east);y=north+continuation*(y-north);
        variance=(1-continuation)*sigma*sigma+continuation*variance;
        float z=v/n.speed,ratio=n.slowOdds/((1+z*z)*(1+z*z));
        float weight=last?-expm1f(-dt/n.correlation):1.f;
        weight*=n.motion.confidence(v,n.speed,quality);
        float stop=(stay+enter)*powf(ratio,weight);
        probability=stop/(stop+move);last=utc;
    }
};

struct ViewNoise {
    // One directional contrast per panel. A site at the middle of
    // a long cell represents less of that cell than a nearby sample.
    float power=.22f,correlationS=90,correlationM=1500,portalM=100;
    Response resolution{1,0,400};
};
struct ClockNoise {
    float drift=1;                       // change of delay variance, s²/s
    float outlier=.02f, outlierSeconds=600;
    float event=12, platform=35;         // timing noise in seconds
    float runningFraction=.10f, minimum=25, maximum=180;
    float disruption=.0001f;             // likelihood floor outside the main prior
};
struct MotionResponse {
    // Scale memory and running scatter as a function of measured speed.
    Response speedMemory,scatter;
    // At a platform the expected distance can be zero. Bound relative
    // cruise uncertainty with the prior on running speed in that case.
    float rateSigma=0;
    // An unexpectedly high Doppler reading challenges the speed map on
    // this leg. Keep the physical braking and acceleration law in both cases.
    float mapError=0,mapSigma=2;
    float standWeight=0,standScale=1,standShape=2;
    float platformM=0,settleSeconds=10;
    // Gaussian overlap with a stop reference. A coarse position
    // spreads its influence over several possible stations.
    float station(float metres,float sigma)const{
        float variance=platformM*platformM+sigma*sigma;
        return platformM/sqrtf(variance)*expf(-.5f*metres*metres/variance);
    }
    float waiting(const StandFilter& p,float metres,float sigma)const{
        return station(metres,sigma)*p.probability*(-expm1f(-p.seconds/settleSeconds));
    }
    // Relative power of a sky count at a slow anchor; returns to one as
    // knowledge of the speed at the time of the report fades.
    Response reception;
    float receptionSeconds=90;
    float conflict(float v,float limit,float variance)const{
        if(!(mapError>0 && v>=0 && std::isfinite(v) && std::isfinite(limit)))return 0;
        float d=std::max(0.f,v-limit);
        float like=expf(-.5f*d*d/(mapSigma*mapSigma+variance));
        return mapError/(mapError+(1-mapError)*like);
    }
    float rf(float speed,float age)const{
        if(!std::isfinite(speed) || (reception.near==1 && reception.far==1))return 1;
        return 1+(reception(speed)-1)*expf(-age/receptionSeconds);
    }
};
}
