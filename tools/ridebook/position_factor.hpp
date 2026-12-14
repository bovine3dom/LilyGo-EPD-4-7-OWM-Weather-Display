// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_density.hpp"

namespace ridebook {
// Distances in local metres. Keep the receiver model separate from the
// timetable, the process noise and any station-event decision.
struct PositionNoise {
    float mapM=12;            // centre-line, parallel tracks and timestamp error
    float tail=4;             // squared residual at half the small-error slope
    float memoryS=6;          // correlated samples from one receiver
    float lostPrior=.01f;     // prior odds of a missing motion hypothesis
    float recoveryM=1500;     // length scale of that hypothesis
    float speedPower=1,speedMps=2;
    float phonePower=1,lagAcceleration=.55f;
    // The Doppler error includes prediction uncertainty perpendicular
    // to the position coordinate. A broad cell has a lower peak.
    float speedLikelihood(float v,CellSpeeds::Moment cell)const{
        float v0=speedMps*speedMps,s2=v0+cell.variance,delta=v-cell.mean;
        float z=1+delta*delta/(tail*s2);
        float p=sqrtf(v0/s2)/(z*z);
        return speedPower==1?p:powf(p,speedPower);
    }

    static float android(float r68){
        // Isotropic normal: 68% circle = sqrt(-2 log(.32)) per-axis sigmas.
        // At planetary scale the observation is effectively uniform on a run.
        return hypotf(5.f,std::min(r68,4.e7f)/1.5095922f);
    }
    float power(float age)const{
        return age>0 && memoryS>0?-expm1f(-age/memoryS):1.f;
    }
};

// One horizontal observation on a dated run. Integrate the likelihood on
// the actual position cells, including loops, zero-width platform atoms,
// both departure phases and the open/tunnel history already in their CDFs.
struct PositionFactor {
    PositionNoise noise;
    float variance,weight;
    PhaseLikelihood score;
    float evidence=0,marginal=0,gridVariance=0,other=0;
    explicit PositionFactor(float sigma,float power=1,PositionNoise model={}):
        noise(model),variance(sigma*sigma+model.mapM*model.mapM),weight(power){}

    // Approximate the path back from a measured anchor to an earlier
    // observation. Condition displacement and speed jointly: Doppler
    // narrows the possible travel, with increasing acceleration variance.
    struct Travel {float mean,variance,weight,speedVariance;};
    Travel previous(CellSpeeds::Moment cell,float seconds,float speed)const{
        float dt=seconds,dv=noise.lagAcceleration*dt,q=dv*dv;
        float xx=dt*dt*(cell.variance+q/3),xv=dt*(cell.variance+q/2);
        float distance=dt*cell.mean,vv=cell.variance+q;
        if(!(speed>=0 && std::isfinite(speed)) || noise.speedPower<=0)return {distance,xx,1,vv};
        float gain=xv/(vv+noise.speedMps*noise.speedMps/noise.speedPower);
        return {std::max(0.f,distance+gain*(speed-cell.mean)),std::max(0.f,xx-gain*xv),
                noise.speedLikelihood(speed,{cell.mean,vv}),vv};
    }

    // A Gaussian core and polynomial tails. A discrepancy on the scale
    // of the uncertainty is common. Very distant reflections have finite cost.
    float likelihood(float squared)const{
        float v=1+squared/(noise.tail*variance);
        return std::max(1e-15f,1/(v*v));
    }
    template<class Residual>
    bool evaluate(const PositionDensity& d,RunKey key,Residual squared,const CellSpeeds* speeds=nullptr,float v=NAN){
        return integrate(d,key,[&](float chain,unsigned phase,int cell){
            float l=likelihood(squared(chain));
            if(speeds && v>=0 && std::isfinite(v))l*=noise.speedLikelihood(v,speeds->cells[phase][cell]);
            return l;
        });
    }
    template<class Sample>
    bool integrate(const PositionDensity& d,RunKey key,Sample sample){
        if(!d.n || d.partial || !(d.total>0))return false;
        evidence=marginal=gridVariance=other=0;
        bool seen[2]={};
        for(unsigned j=0;j<d.n;++j){
            const auto& p=d.paths[j];
            if(!sameRun(key,p.key) || seen[p.alternate])return false;
            seen[p.alternate]=true;
            float fraction=p.mass/d.total;
            if(p.alternate)other=fraction;
            for(int i=0;i<MotionLaw::Cells;++i){
                float a=p.x[i],width=p.x[i+1]-a;
                float middle=a+.5f*width;
                int cell=p.reverse?MotionLaw::Cells-1-i:i;
                auto at=[&](float chain){return sample(chain,p.alternate,cell);};
                float l=at(middle);
                // Three-point Gauss-Legendre on extended cells.
                if(width>0){
                    float offset=.387298335f*width;
                    l=(8*l+5*(at(middle-offset)+at(middle+offset)))/18;
                }
                float mass=fraction*p.law.mass(i);
                evidence+=mass*l;
                gridVariance+=mass*width*width/12;
                float tempered=weight==1?l:powf(l,weight);
                score.phase[p.alternate][cell]=tempered;
                marginal+=mass*tempered;
            }
        }
        // An alternative can have negligible mass, or be the only phase.
        for(int i=0;i<2;++i)if(!seen[i])std::fill_n(score.phase[i],MotionLaw::Cells,1.f);
        return std::isfinite(evidence) && evidence>0;
    }
    float apply(RideSession& trip,uint32_t fix,uint32_t at)const{
        auto& joint=trip.joint;
        if(joint.fix!=fix)joint.n=0;
        joint.fix=fix;
        auto state=joint.get(trip.selected,other);
        if(!state)return 1;
        float gain=state->condition(score);
        if(!joint.at || int32_t(at-joint.at)>0)joint.at=at;
        ++trip.revision;
        return gain;
    }
    // Approximate marginal likelihood of reacquiring this track outside
    // the current cells. A large along-track error can mean our forecast
    // was wrong. A large *cross-track* error also penalises that explanation.
    float recovery(float lateral)const{
        float scale=sqrtf(variance);
        return noise.lostPrior*(scale/(noise.recoveryM+scale))*likelihood(lateral*lateral);
    }
};
}
