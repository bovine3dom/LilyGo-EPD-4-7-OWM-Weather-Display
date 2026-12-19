// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "endurance.h"
#include "phone_assist.h"

namespace badge::phone {
// Moments are for choosing a measurement only. They never replace the map
// distribution. Accumulate relative to the marker for float precision.
struct Prediction {
    float mass=0,x=0,y=0,xx=0,xy=0,yy=0;
    float speed=NAN,velocitySigma=NAN,waiting=0,ambiguity=0;
    void add(float a,float b,float w){
        x+=w*a;y+=w*b;xx+=w*a*a;xy+=w*a*b;yy+=w*b*b;mass+=w;
    }
    void finish(){
        if(!(mass>0))return;
        x/=mass;y/=mass;
        xx=std::max(0.f,xx/mass-x*x);yy=std::max(0.f,yy/mass-y*y);
        float bound=sqrtf(xx*yy);xy=std::clamp(xy/mass-x*y,-bound,bound);
    }
    // Prior-predictive residual. A cross-track error can matter even
    // when the along-track position remains uncertain by kilometres.
    float surprise(float dx,float dy,float sigma,float measuredMps,float mapSigma=15,float scale=3)const{
        if(!(mass>0 && sigma>=0 && std::isfinite(sigma)))return 0;
        float a=dx-x,b=dy-y,v=mapSigma*mapSigma+sigma*sigma;
        // Evaluate det(C+vI) without losing the noise term on a long straight.
        float det=std::max(0.f,xx*yy-xy*xy)+v*(xx+yy+v);
        float z2=std::max(0.f,(a*a*yy+b*b*xx-2*a*b*xy+v*(a*a+b*b))/det);
        if(measuredMps>=0 && std::isfinite(speed) && std::isfinite(velocitySigma)){
            float d=measuredMps-speed;
            z2=std::max(z2,d*d/(4+velocitySigma*velocitySigma));
        }
        float z=z2/(scale*scale);
        return z<1?z*z/(1+z*z):1/(1+1/z/z);
    }
    // Soft minimum over the actual route/phase mixture. A point between
    // two distant narrow peaks can be near the mean and still unexpected.
    static float disagreement(Prediction* paths,unsigned n,float x,float y,float sigma,float temper=6){
        float support=0,weight=0;
        for(unsigned j=0;j<n;++j){
            auto& p=paths[j];if(!(p.mass>0))continue;
            p.finish();
            support+=p.mass*expf(-temper*p.surprise(x,y,sigma,NAN));
            weight+=p.mass;
        }
        return weight>0?-logf(support/weight)/temper:0;
    }
    struct Risk {
        float major,minor;
        // For a calibrated law the expected energy score is E|X-X'|/2.
        // Moment-match an ellipse and integrate the projected standard
        // deviation over direction (four midpoint angles per quadrant).
        float metres()const{
            float sum=0;
            for(float q:{.03806023f,.30865828f,.69134172f,.96193977f})sum+=sqrtf(major*q+minor*(1-q));
            return .22155673f*sum;
        }
        float after(float sigma)const{
            float r=sigma*sigma;
            return Risk{major*r/(major+r),minor*r/(minor+r)}.metres();
        }
    };
    Risk risk()const{
        float centre=(xx+yy)*.5f,half=hypotf((xx-yy)*.5f,xy);
        return {centre+half,std::max(0.f,centre-half)};
    }
};

struct ValueModel {
    // Initial costs in equivalent metres of expected energy score. Keep
    // acquisition priors separate from observation likelihoods in fusion.
    float gpsSigma=20,networkSigma=180,pairSigma=600;
    float gpsCost=50,checkCost=14,opportunity=30;
    float approachS=90,widthS=48,phaseM=155,conflictM=400,branchM=110;
    float gpsYield=.8f,networkYield=.45f,cacheYield=.08f,partialYield=.25f;
    float localReturnS=55,conflictReturnS=9,decayS=180;
    float scheduledSpread=300,checkLeadS=20;
    uint32_t checkGap=180000,checkInterval=480000,emptyLimit=3600000;
};
struct Decision {
    enum Action:uint8_t {Wait,Check,Search};
    Action action=Wait;
    float gps=0,cheap=0,call=0,opening=0,risk=0,surprise=0,opportunity=0;
    uint32_t gpsWait=0,cheapWait=0;
    void choose(){
        // Waiting is always available, at zero cost. A timer can release
        // a radio budget, but cannot spend it on a negative-value search.
        action=Wait;
        if(!cheapWait && cheap>0)action=Check;
        if(!gpsWait && gps>0 && (action==Wait || gps>cheap))action=Search;
    }
};
// Learn the probability of a fresh response separately for each channel.
// A reply without a GPS solution can still carry useful code measurements.
struct Yield {
    float yes=0,total=0;
    void record(bool useful){yes=.9f*yes+int(useful);total=.9f*total+1;}
    float mean(float prior)const{return (4*prior+yes)/(4+total);}
};
struct Requests {
    Planner gps;
    ValueModel model;
    Yield fixes,checks;
    uint32_t last=0,gap=0,checkedAt=0,checkInterval=0;
    unsigned failures=0,empty=0;
    bool network=true;
    void start(Kind k,uint32_t now){
        if(k==Locate)gps.start(now);
        last=now;gap=model.checkGap;
    }
    void result(Kind k,uint32_t now,bool heard,bool useful,unsigned supported=0,Reason reason=None){
        if(k==Locate){
            gps.result(heard,now);
            // A legacy clock, cache hit or refusal tells us nothing about
            // GPS reception. The ordinary link cooldown still applies.
            if(heard && (reason==Acquired || reason==NoFix || reason==Wide || reason==TooOld))
                fixes.record(reason==Acquired);
        }else if(k==CheckCache){
            // Expiry is independent of the full search clock. A later
            // successful GPS request cannot undo a string of empty caches.
            checkedAt=now;
            empty=heard && useful?0:std::min(4u,empty+1);
            checkInterval=std::min(model.emptyLimit,model.checkInterval<<empty);
            if(heard && supported){
                network=supported==2;
                checks.record(useful);
            }else if(heard)checkInterval=model.emptyLimit; // legacy clock
        }
        last=now;
        failures=heard?0:std::min(4u,failures+1);
        gap=model.checkGap<<failures;
    }
    uint32_t checkWait(uint32_t now)const{
        return std::max(eco::left(gap,now-last),eco::left(checkInterval,now-checkedAt));
    }
    Decision decide(uint32_t now,uint32_t age,const eco::Scene& s,const Prediction& p,
                    float shock,bool retry=false)const{
        Decision d;auto& m=model;
        d.gpsWait=gps.remaining(now);d.cheapWait=checkWait(now);
        d.surprise=shock;
        float t=age*.001f;
        float callZ=(s.phaseIn*.001f-m.approachS)/m.widthS;
        float approach=s.model?expf(-.5f*callZ*callZ):0;
        // A platform observation and the predicted arrival concern the same
        // stop. Use the strongest indication, not three independent votes.
        float at=std::max(p.waiting,float(s.station || (s.platform && !p.mass)));
        d.call=std::max(approach,at);
        float exit=1;
        if(s.model && s.trusted && s.tunnel.bore && !s.open && !s.goodSky){
            float left=s.dir>0?s.tunnel.hi-s.chain:s.chain-s.tunnel.lo;
            float spread=hypotf(std::max(0.f,s.sigma),std::max(10.f,s.mps*3));
            exit=.5f*erfcf(.70710678f*(left-10*s.mps)/spread);
            if(eco::phoneOpening(s))exit=std::max(exit,.8f);
        }
        d.opening=exit;
        // Value of settling a stop, a route split or a recent contradiction
        // over the approaching leg, even with a tight current position.
        float future=std::max({m.phaseM*d.call,m.conflictM*shock,m.branchM*p.ambiguity});
        float stale=-expm1f(-t/m.decayS);
        float hazard=hypotf(future,stale*(s.model?110.f:350.f));
        auto risk=p.risk();
        // A missing forecast has bootstrap value; a station atom has zero
        // instantaneous spread but can have high release uncertainty.
        if(!(p.mass>0))risk={250000,250000};
        d.risk=risk.metres();
        auto reduction=[&](float sigma){
            float spatial=std::max(0.f,d.risk-risk.after(sigma));
            return hypotf(spatial,hazard*hazard/hypotf(hazard,sigma));
        };
        float likely=fixes.mean(m.gpsYield)*(s.goodSky?1:s.weakSky?.55f:.9f);
        float withFix=reduction(m.gpsSigma);
        float partial=m.partialYield*reduction(m.pairSigma);
        float cheap=network?checks.mean(m.networkYield)*reduction(m.networkSigma):
                            checks.mean(m.cacheYield)*withFix;
        float search=likely*withFix+(1-likely)*std::max(partial,cheap);
        // A fresh agreeing local stream will usually give us the same
        // information for free. Conflict shortens that expected wait.
        float need=retry?1:-expm1f(-t/(m.localReturnS+shock*(m.conflictReturnS-m.localReturnS)));
        float next=std::max(0.f,1-d.call)*std::max(0.f,1-t/600);
        // Inside a bore, the benefit of waiting for open sky also grows
        // with position uncertainty. A large spread alone should not spend
        // the next portal's request underground.
        d.opportunity=m.opportunity*next+need*(1-exit)*search;
        // A normal search opportunity makes the full benefit available.
        // Before it, only the value of resolving a fresh conflict can
        // justify moving the next opportunity. Count the risk once.
        bool broad=!s.visible || !s.model || !std::isfinite(s.sigma) || s.sigma>=m.scheduledSpread;
        bool due=(retry || age>=600000 || (broad && age>=60000)) && eco::phoneOpening(s);
        float benefit=due?search:std::min(search,likely*m.conflictM*shock);
        d.gps=need*exit*benefit-m.gpsCost-d.opportunity;
        // A check just before the GPS budget reopens duplicates much of
        // that opportunity. Discount its value over the link setup time.
        float lead=d.gpsWait && m.checkLeadS>0?-expm1f(-float(d.gpsWait)*.001f/m.checkLeadS):1.f;
        d.cheap=lead*need*cheap-m.checkCost;
        d.choose();
        return d;
    }
};
}
