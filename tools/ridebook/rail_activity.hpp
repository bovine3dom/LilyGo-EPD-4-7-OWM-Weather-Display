// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_turn.hpp"

namespace ridebook {
// One signed Sidecar rolling score, after handling attenuation. Adjacent
// blocks share carriage and handset noise. Use a fractional log likelihood
// per three seconds. The score is a contrast, never a measured speed.
struct RollingNoise {
    float power=.35f,scaleMps=4;
    float ratio(float score,float speed)const{
        float v2=speed*speed;
        return expf(power*score*(v2/(v2+scaleMps*scaleMps)-.5f));
    }
};
// Three seconds of high-pass vibration and the norm of the mean horizontal
// acceleration. The handset's forward direction is unknown. A single sample
// measures a change of speed, not its sign or an absolute displacement.
struct CarriageSample {
    TurnObservation span;
    float vibration=NAN,horizontal=NAN;
    bool valid()const{
        auto available=[](float x){return x>=0 && std::isfinite(x);};
        return span.valid() && (available(vibration) || available(horizontal)) &&
               (available(vibration) || std::isnan(vibration)) && (available(horizontal) || std::isnan(horizontal));
    }
};
struct ActivitySettings {
    float idle=.018f,rolling=.075f,scale=2.5f,logWidth=1;
    float response=.45f,thrustSigma=.14f,thrustWeight=.45f;
    float power=.65f,correlationS=9,tiltDeg=7,handling=1,gapS=.12f,coupled=.85f;
};
struct ActivityNoise:ActivitySettings {
    struct Likelihood {
        ActivitySettings model;
        CarriageSample s;
        float trust,weight;
        float ratio(float speed,float change=NAN)const{
            using Student=TurnModel::Likelihood;
            auto& m=model;
            float joint=1;
            if(std::isfinite(s.vibration)){
                auto density=[&](float v){
                    float moving=v*v/(m.scale*m.scale+v*v);
                    float expected=m.idle+(m.rolling-m.idle)*moving;
                    return Student::density(logf((.001f+s.vibration)/(.001f+expected)),m.logWidth);
                };
                joint*=density(speed)/(.5f*(density(0)+density(30)));
            }
            if(std::isfinite(s.horizontal) && std::isfinite(change)){
                // Fold the symmetric measurement distribution about zero.
                // Either launch or braking can explain the same sample.
                auto thrust=[&](float a){
                    return Student::density(s.horizontal-m.response*a,m.thrustSigma)+
                           Student::density(s.horizontal+m.response*a,m.thrustSigma);
                };
                float ramp=thrust(change/s.span.seconds());
                joint*=1+m.thrustWeight*(ramp/(.5f*(thrust(0)+thrust(TrainRates::Power)))-1);
            }
            // One common handling explanation for both measurements.
            return 1+trust*(joint-1);
        }
        float cell(CellSpeeds::Moment a,CellSpeeds::Moment b)const{
            float uncertainty=.5f*(a.variance+b.variance);
            // Use conditional speed uncertainty to soften the likelihood.
            float r=ratio(.5f*(a.mean+b.mean),b.mean-a.mean);
            return 1+(r-1)/sqrtf(1+uncertainty/(model.scale*model.scale));
        }
    };
    Likelihood likelihood(CarriageSample s)const{
        auto sq=[](float x){return x*x;};
        auto& m=s.span;
        float activity=sq(m.tiltDeg/tiltDeg)+sq(m.gapS/gapS)+
                       (std::isfinite(m.accelRms)?sq(m.accelRms/handling):1);
        return {*this,s,coupled/(1+activity),power*(correlationS>0?-expm1f(-m.seconds()/correlationS):1)};
    }
};
}
