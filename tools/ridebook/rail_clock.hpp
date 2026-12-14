// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_belief.hpp"
#include "rail_kinematics.hpp"
#include "rail_evidence.hpp"

namespace ridebook {
// Quantile transport. Positive z points forward along the line, so the
// clock runs from late to early. Each endpoint stays on the same path
// when an RF observation changes the mass between two endpoints.
struct DelayProfile {
    float lag[MotionLaw::Cells+1]{},scale=0;
    float sample(float z)const{
        int l=0,r=MotionLaw::Cells;
        while(r-l>1){int m=(l+r)/2;if(z<MotionLaw::z(m))r=m;else l=m;}
        float f=(z-MotionLaw::z(l))/(MotionLaw::z(r)-MotionLaw::z(l));
        return lag[l]+(lag[r]-lag[l])*f;
    }
    float median()const{return lag[MotionLaw::Half];}
    void measure(){
        float sum=0;
        for(int i=0;i<MotionLaw::Cells;++i){
            float a=lag[i]-median(),b=lag[i+1]-median();
            sum+=(MotionLaw::normal(i+1)-MotionLaw::normal(i))*(a*a+a*b+b*b)/3;
        }
        scale=sqrtf(sum);
    }
};

// The robust clock filter compresses the likelihood of the observations.
// Integrate this likelihood against the timetable once, after replay.
struct DelayState {
    float seconds=0,variance=0,logEvidence=0;
    uint32_t at=0;
    PlatformClock platform;
    DepartureBelief departure;
    static constexpr float Drift=ClockNoise{}.drift;
    void observation(uint32_t t,float z,float noise,bool interval=false,float hi=0,const ClockNoise& settings={}){
        if(!t || (at && t<=at))return;
        platform={};
        if(interval)z=std::clamp(at?seconds:0.f,z,hi);
        if(!at){
            seconds=z;variance=noise*noise;at=t;return;
        }
        float pred=variance+settings.drift*(t-at),err=z-seconds;
        float narrow=pred+noise*noise,wide=narrow+settings.outlierSeconds*settings.outlierSeconds;
        // A broad error channel allows an isolated bad interpolation.
        // Integrate over those two cases before reducing to one Gaussian.
        auto likelihood=[&](float v){return expf(-.5f*err*err/v)/sqrtf(v);};
        float a=(1-settings.outlier)*likelihood(narrow),b=settings.outlier*likelihood(wide);
        float evidence=std::max(1.e-30f,a+b);
        // Compare with a common reference density of 1/(60 sqrt(2 pi)).
        logEvidence+=logf(60*evidence);
        float p=a/evidence,ka=pred/narrow,kb=pred/wide,k=kb+p*(ka-kb);
        float between=(ka-kb)*err;
        seconds+=k*err;
        variance=pred*(1-k)+p*(1-p)*between*between;
        at=t;
    }
    void position(const RunPlan& q,Position p,const ClockNoise& settings={}){
        auto x=q.at(p);
        if(x.phase==Phase::Between){
            float noise=std::clamp(settings.runningFraction*(x.upper-x.lower),settings.minimum,settings.maximum);
            observation(p.utc,float(x.seconds),hypotf(noise,x.radius),false,0,settings);
        }else if(x.phase==Phase::Platform){
            for(unsigned j=0;j<q.n;++j)if(q.stop(j).id==x.toward && !(q.flags(j)&1)){
                if(!at){
                    platform=PlatformClock::observe(q,j,p);
                    if(platform.call>=0){
                        seconds=platform.delay(.5f);
                        float spread=(platform.delay(.75f)-platform.delay(.25f))/1.349f;
                        variance=std::max(settings.event*settings.event,spread*spread);at=p.utc;
                        break;
                    }
                }
                observation(p.utc,float(int64_t(p.utc)-q.dep(j)),settings.platform,true,float(int64_t(p.utc)-q.arr(j)),settings);
                break;
            }
        }
    }
    // Replay the retained observations in timestamp order. A timed visit
    // takes priority over a position from the same receiver epoch.
    void fit(const RunPlan& q,const Evidence& events,const Trail& trail,Position last,Position previous={},uint32_t station=0,const ClockNoise& settings={}){
        *this={};unsigned i=0,j=0;
        while(i<events.n || j<trail.n){
            if(i<events.n && (j==trail.n || events.items[i].utc<=trail.points[j].utc)){
                auto e=events.items[i++];int k=q.eventCall(e);
                if(k>=0 && (!last.utc || e.utc<=last.utc)){
                    auto clock=e.departure?q.dep(k):q.arr(k);
                    observation(e.utc,float(int64_t(e.utc)-clock),settings.event,false,0,settings);
                }
            }else{
                auto p=trail.points[j++];
                if(!last.utc || p.utc<last.utc)position(q,p,settings);
            }
        }
        if(last.utc){
            position(q,last,settings);
            // A fix far beyond a platform before departure is evidence
            // against this train, as well as against its waiting phase.
            if(!previous.utc)previous=paceOrigin(trail,last);
            departure=departureBelief(q,last,last.mps,last.spread,previous,station?station:last.stationOnly,&events);
            // The alignment is one hypothesis. Charge its prior once
            // for the active leg, independent of the number of fixes.
            logEvidence+=logf(departure.evidence)-q.routeCostAt(last);
        }
    }
    // The total is the likelihood for the train. Divide each cell by
    // this same total to obtain the conditional distribution of delay.
    // The timetable scan only needs the integral. The retained trains
    // also use the inverse CDF for the trajectories and the map.
    float integrate(DelayProfile* profile=nullptr,const ClockNoise& settings={})const{
        using M=MotionLaw;
        if(!at || platform.call>=0){
            if(profile){
                for(int i=0;i<=M::Cells;++i){
                    float p=1-M::normal(i);
                    profile->lag[i]=at?platform.delay(p):SchedulePrior::quantile(p);
                }
                profile->measure();
            }
            return at?platform.high-platform.low:1.f;
        }
        M law;float sigma=sqrtf(variance),a=seconds-sigma*M::z(0);
        for(int i=1;i<=M::Cells;++i){
            float b=seconds-sigma*M::z(i);
            float prior=SchedulePrior::overlap(.5f*(a+b),.5f*(a-b));
            // Broad disruption channel. A measured train can run over an hour late.
            law.cdf[i]=law.cdf[i-1]+(M::normal(i)-M::normal(i-1))*std::max(settings.disruption,prior);
            a=b;
        }
        float total=law.cdf[M::Cells];
        if(profile){
            for(float& v:law.cdf)v/=total;
            for(int i=0;i<=M::Cells;++i)profile->lag[i]=seconds-sigma*law.quantile(M::normal(i));
            profile->measure();
        }
        return total;
    }
    int score()const{return at?int(lroundf(-600*(logEvidence+logf(integrate())))):INT32_MAX;}
};

// The index interpolates time along each leg. Uncertainty grows in
// the middle of a long leg and shrinks again near the scheduled calls.
// Use the disruption channel from the service clock, with a decaying tail.
struct PassageNoise {
    ClockNoise clock;
    float minimumSeconds=30,midpointFraction=.15f;
    float change=.02f,memorySeconds=12*3600,correlationSeconds=30,paceFraction=.30f;
    float radius(float span,float fraction)const{
        float scale=2*sqrtf(std::max(0.f,fraction*(1-fraction)));
        return std::max(minimumSeconds,midpointFraction*span*scale);
    }
    float likelihood(float delta,float radius)const{
        float normal=SchedulePrior::overlap(delta,radius);
        if(delta<0 || !(clock.outlierSeconds>0))return normal;
        float beyond=std::max(0.f,delta-SchedulePrior::Late);
        return std::max(normal,clock.disruption*expf(-beyond/clock.outlierSeconds));
    }
    // The odds compare a continuing trip with a fresh draw over
    // the search keys. Nearby epochs provide less independent evidence.
    float repeatOdds(float dt)const{
        if(!(dt>0 && memorySeconds>0))return 0;
        float independent=correlationSeconds>0?-expm1f(-dt/correlationSeconds):1.f;
        float p=(1-change)*expf(-dt/memorySeconds)*independent;
        return p/std::max(1.e-6f,1-p);
    }
    float continuation(uint32_t oldTime,float oldDelta,float oldRadius,
                       uint32_t time,float delta,float radius,bool sameLeg)const{
        if(!oldTime || time<=oldTime)return 0;
        // Match the variance of a uniform interpolation interval.
        // DelayState includes the same drift and broad error channel as RailFusion.
        DelayState lag;
        float variance=(oldRadius*oldRadius+radius*radius)/3;
        if(sameLeg && variance>0){
            // Both points share the interpolation error of a long leg.
            // Its change also depends on the elapsed running time.
            float pace=paceFraction*(time-oldTime);
            variance*=pace*pace/(variance+pace*pace);
        }
        lag.at=oldTime;lag.seconds=oldDelta;lag.variance=variance;
        lag.observation(time,delta,clock.event,false,0,clock);
        // Convert its reference density to the area of SchedulePrior.
        return expf(lag.logEvidence)*(SchedulePrior::Early/(60.f*sqrtf(2*3.14159265f)));
    }
    // Cover 99% of the exponential excess-delay component for discovery.
    int latest()const{
        return SchedulePrior::Late+(clock.disruption>0 && clock.outlierSeconds>0?
            int(ceilf(logf(100.f)*clock.outlierSeconds)):0);
    }
};
}
