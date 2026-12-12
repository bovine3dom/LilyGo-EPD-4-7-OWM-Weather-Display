// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "run_plan.hpp"

namespace ridebook {
// Relative support in natural log units. Each factor compares two physical hypotheses
// given the same measurements. Independent likelihood ratios multiply, so their logs add.
struct Support {
    float logWeight=0;
    void favour(float ratio){logWeight+=logf(ratio);}
    void gaussian(float residual,float variance){logWeight-=.5f*residual*residual/variance;}
    // A single Doppler sample can be an outlier. Use a Student t residual with three degrees of freedom.
    void robust(float residual,float scale){logWeight-=2*log1pf(residual*residual/(3*scale*scale));}
    // Correlated observations get at most the stronger of their two penalties.
    void penaliseOnce(Support a,Support b){logWeight+=std::min(a.logWeight,b.logWeight);}
    float weight()const{return expf(logWeight);}
    float probability()const{return 1/(1+expf(-logWeight));}
};

// A lower time bound with a finite penalty for crossing it. The odds and noise scales
// below are engineering priors. Keep them separate from timestamps in the recorded trip.
struct NotBefore {
    int64_t utc=0;
    float odds=1;
    void compare(Support& waiting,int64_t when)const{if(when<utc)waiting.favour(odds);}
    float remaining(int64_t start,float elapsed)const{return std::max(0.f,float(utc-start)-elapsed);}
};
inline NotBefore departureRule(const RunPlan& q,unsigned i){
    // A regular, published boarding time. Estimated, passing and request calls carry no such promise.
    if(q.typical || i+1>=q.n || (q.flags(i)&7))return {};
    return {q.dep(i),1000.f};
}

// A first observation at a platform gives an interval, not an arrival
// timestamp. Condition the running clock on presence at this time. A train
// that arrives early waits for its advertised departure.
struct PlatformClock {
    int call=-1;
    float low=0,high=0;
    float delay(float p)const{return SchedulePrior::quantile(low+p*(high-low));}
    static PlatformClock observe(const RunPlan& q,unsigned i,Position p){
        if(!departureRule(q,i).utc || !(p.mps<1 || p.stationOnly==q.stop(i).id) ||
           (p.stationOnly!=q.stop(i).id && fabsf(p.chain-q.stop(i).chain)>65))return {};
        int64_t t=p.utc;
        float lo=t<=q.dep(i)?0:SchedulePrior::cdf(float(t-q.dep(i)));
        // A departure-only origin places no upper bound on the delay.
        float hi=!i && q.arr(i)==q.dep(i)?1:SchedulePrior::cdf(float(t-q.arr(i)));
        if(hi<=lo)return {};
        return {int(i),lo,hi};
    }
};

// Two possible phases of the same train: still at the call, or already moving away.
// Resolve the phase at the measurement epoch. Repainting advances the winning trajectory
// without making its previous predictions into new observations.
struct DepartureBelief {
    int call=-1;float waiting=NAN,evidence=1; // conditional phase and marginal likelihood
    bool held()const{return call>=0 && waiting>.5f;}
    float alternative()const{return call<0?0:held()?1-waiting:waiting;}
};
struct DepartureFactors {float timetable=1,position=1,motion=1,visit=1;};
inline DepartureBelief departureBelief(const RunPlan& q,Position p,float mps,float sigma,
                                       Position previous,uint32_t station,const Evidence* events=nullptr,DepartureFactors* factors=nullptr){
    if(q.n<2 || !p.utc || !q.active(p.utc) || !std::isfinite(p.chain))return {};
    const int dir=q.stop(q.n-1).chain>q.stop(0).chain?1:-1;
    if(p.dir && p.dir!=dir)return {};
    // The leg selected by the point alone implies departure from its first call.
    // On the approach the normal arrival model already has the next call ahead of it.
    int i=int(q.n)-1;
    while(i>=0 && (p.chain-q.stop(i).chain)*dir<0)--i;
    if(i<0 || unsigned(i+1)>=q.n)return {};
    const auto rule=departureRule(q,i);
    if(rule.utc<=p.utc)return {};
    const auto& stop=q.stop(i);
    if((p.stationOnly && p.stationOnly!=stop.id) || (station && station!=stop.id))return {};
    Support wait;
    rule.compare(wait,p.utc);
    // Compare a train anywhere along a platform with a free position on the outbound leg.
    // The station reference and the receiver have separate position uncertainties.
    constexpr float platformSigma=120.f;
    float offset=(p.chain-stop.chain)*dir;
    Support position;position.gaussian(offset,platformSigma*platformSigma+sigma*sigma);
    wait.logWeight+=position.logWeight;
    // The along-track speed and the displacement can share receiver samples. Use the
    // stronger contradiction once. A common station offset cancels in the displacement.
    Support speed,progress;
    if(std::isfinite(mps)){
        speed.robust(mps,2.f);
        speed.logWeight=std::max(speed.logWeight,-logf(30.f)); // Limit the vote from one speed sample.
    }
    if(previous.utc && previous.utc<p.utc && p.utc-previous.utc>=15 && p.utc-previous.utc<=120 && previous.dir==dir &&
       !previous.stationOnly && (previous.chain-stop.chain)*dir>=0){
        float moved=(p.chain-previous.chain)*dir;
        if(moved>0)progress.robust(moved,hypotf(1.414214f*sigma,10.f));
    }
    wait.penaliseOnce(speed,progress);
    Support visit;
    if(station==stop.id)visit.favour(100.f);
    if(events)for(unsigned j=events->n;j>0;--j){
        auto e=events->items[j-1];if(e.utc>p.utc)continue;
        int k=q.eventCall(e);if(k<0)continue;
        if(k==i && e.departure)visit.favour(1.f/100000.f);
        break;
    }
    wait.logWeight+=visit.logWeight;
    // A stationary measurement near the platform supplies no evidence
    // of an early exit. Keep a second phase for measured outward motion.
    if(offset<=315 && (mps<1 || station==stop.id || p.stationOnly==stop.id) &&
       !(mps>=1) && !progress.logWeight && visit.logWeight>=0){
        if(factors)*factors={rule.odds,position.weight(),1,visit.weight()};
        return {i,1,1};
    }
    if(factors)*factors={rule.odds,position.weight(),expf(std::min(speed.logWeight,progress.logWeight)),visit.weight()};
    // Marginalise the two phases for the train weight. The running
    // likelihood is the reference. A station hit is already timed.
    float evidence=std::min(1.f,(1+wait.weight())/(1+rule.odds));
    return {i,wait.probability(),evidence};
}
}
