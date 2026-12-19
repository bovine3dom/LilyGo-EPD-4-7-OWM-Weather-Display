// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "position_factor.hpp"

namespace ridebook {
// Signed gyro integral about gravity, clockwise positive. The phone can face
// either way. Times refer to the measurement interval on the journey clock.
struct TurnObservation {
    uint32_t start=0,end=0;
    float rightDeg=0,tiltDeg=0,accelRms=NAN,gapS=0,extraSigmaDeg=0;
    float seconds()const{return int32_t(end-start)*.001f;}
    bool valid()const{
        return seconds()>0 && std::isfinite(rightDeg) && tiltDeg>=0 && gapS>=0 &&
               extraSigmaDeg>=0 && std::isfinite(tiltDeg+gapS+extraSigmaDeg) &&
               (std::isnan(accelRms) || (accelRms>=0 && std::isfinite(accelRms)));
    }
};

// Initial parameters for paired offline trials. Keep the two explanations
// for a rotation (train and handling) in the same likelihood at every cell.
struct TurnModel {
    float carriageM=24,stepM=12;
    float gyroDegRootS=.35f,biasDegS=.15f,mapDeg=2.5f;
    float coupled=.85f,tiltDeg=6,accelMps2=1.5f,gapS=.2f,handDeg=35;
    float power=.5f,correlationS=6;
    struct Direction {float east,north;};

    // Integrate local changes of the carriage axis. The axis has period pi:
    // reversing at a terminal does not rotate the body of the carriage.
    // Small steps retain the winding number on a loop or a tight bend.
    template<class Chord> float predict(float from,float to,Chord chord)const{
        if(!std::isfinite(from) || !std::isfinite(to) || !(carriageM>0 && stepM>0))return NAN;
        if(from==to)return 0;
        float length=fabsf(to-from);
        int n=int(std::clamp(ceilf(length/stepM),1.f,64.f));
        Direction last{};float angle=0;
        for(int i=0;i<=n;++i){
            float s=from+(to-from)*(float(i)/n);
            auto d=chord(s-.5f*carriageM,s+.5f*carriageM);
            if(!(d.east || d.north) || !std::isfinite(d.east+d.north))return NAN;
            if(i){
                float cross=last.north*d.east-last.east*d.north;
                float dot=last.north*d.north+last.east*d.east;
                angle+=dot<0?atan2f(-cross,-dot):atan2f(cross,dot);
            }
            last=d;
        }
        return angle*57.295779513f;
    }
    struct Likelihood {
        float angle,trust,sigma,background,weight;
        // Student t with three degrees of freedom. Retain the scale term
        // when comparing a steady handset with arbitrary hand movement.
        static float density(float delta,float scale){
            float z=delta/scale,u=1+z*z/3;
            return 1/(scale*u*u);
        }
        float ratio(float prediction)const{
            if(!std::isfinite(prediction) || !(background>0))return 1;
            return (1-trust)+trust*density(angle-prediction,sigma)/background;
        }
    };
    Likelihood likelihood(const TurnObservation& s)const{
        float dt=s.seconds();
        auto square=[](float x){return x*x;};
        float activity=square(s.tiltDeg/tiltDeg)+square(s.gapS/gapS)+
                       (std::isfinite(s.accelRms)?square(s.accelRms/accelMps2):1.f);
        float sigma=sqrtf(square(mapDeg)+dt*square(gyroDegRootS)+square(dt*biasDegS)+square(s.extraSigmaDeg));
        float w=power*(correlationS>0?-expm1f(-dt/correlationS):1.f);
        return {s.rightDeg,coupled/(1+activity),sigma,Likelihood::density(s.rightDeg,handDeg),w};
    }
};

// A fresh query reuses the filter's density buffer. Retain only the first
// endpoint of each trajectory, in travel order, for one resident service.
struct TurnStart {
    struct Row {bool present=false,reverse=false;float x[MotionLaw::Cells+1];};
    Row phase[2];
    RunKey run{};
    bool take(const PositionDensity& d,RunKey key){
        run=key;phase[0].present=phase[1].present=false;
        if(d.partial || !d.n)return false;
        for(unsigned j=0;j<d.n;++j){
            auto& p=d.paths[j];auto& r=phase[p.alternate];
            if(!sameRun(key,p.key) || r.present)return false;
            r.present=true;r.reverse=p.reverse;
            for(int i=0;i<=MotionLaw::Cells;++i)r.x[i]=p.x[p.reverse?MotionLaw::Cells-i:i];
        }
        return true;
    }
    template<class Chord,class Model> bool score(const PositionDensity& end,const TurnObservation& s,
                                                 const Model& model,Chord chord,PositionFactor& factor)const{
        if(!s.valid() || !(model.power>0))return false;
        for(unsigned j=0;j<end.n;++j){
            auto& p=end.paths[j];auto& r=phase[p.alternate];
            if(!r.present || p.reverse!=r.reverse)return false;
        }
        auto obs=model.likelihood(s);
        factor.weight=obs.weight;
        // Pair identical quantiles in the two projections. Independent draws
        // from the two marginals would invent movement at a station.
        return factor.cells(end,run,[&](float lo,float hi,unsigned alt,int cell){
            const auto& r=phase[alt];if(!r.present)return 1.f;
            if(r.reverse)std::swap(lo,hi);
            auto at=[&](float fraction){
                float from=r.x[cell]+fraction*(r.x[cell+1]-r.x[cell]);
                float to=lo+fraction*(hi-lo);
                // Expanding marginal uncertainty can move a boundary back
                // along a directed service. It supplies no physical yaw.
                if(r.reverse?to>from:to<from)return 1.f;
                return obs.ratio(model.predict(from,to,chord));
            };
            constexpr float a=.387298335f;
            return (5*at(.5f-a)+8*at(.5f)+5*at(.5f+a))/18;
        }) && factor.score.valid();
    }
};
}
