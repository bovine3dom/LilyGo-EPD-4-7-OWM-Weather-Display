// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "tunnel_forecast.hpp"
#include "rail_density.hpp"
#include "portal_factor.hpp"
namespace ridebook {
// Conditional delay state (seconds). The clock advances the variance, not the mean.
// A stop timestamp measures delay directly. A fix between calls measures an interpolated passage.
struct DelayState {
    float seconds=0,variance=0;uint32_t at=0;
    static constexpr float Drift=1.f; // s² of delay per second, initial engineering prior
    void observation(uint32_t t,float z,float noise,bool interval=false,float hi=0){
        if(!t || (at && t<=at))return;
        if(interval)z=std::clamp(at?seconds:0.f,z,hi);
        if(!at){seconds=z;variance=noise*noise;at=t;return;}
        float pred=variance+Drift*(t-at),r=noise*noise,err=z-seconds;
        // Bound the influence of one unexpected passage near a signal or a platform approach.
        r*=std::max(1.f,err*err/(9.f*(pred+r)));float gain=pred/(pred+r);
        seconds+=gain*err;variance=pred*(1-gain);at=t;
    }
    void position(const RunPlan& q,Position p){
        auto x=q.at(p);if(x.phase==Phase::Between){
            // Interpolation across a long express leg has more uncertainty than a timed platform event.
            float noise=std::clamp(.10f*(x.upper-x.lower),25.f,180.f);
            observation(p.utc,float(x.seconds),hypotf(noise,x.radius));
        }else if(x.phase==Phase::Platform){for(unsigned j=0;j<q.n;++j)if(q.stop(j).id==x.toward && !(q.flags(j)&3)){
            observation(p.utc,float(int64_t(p.utc)-q.dep(j)),35,true,float(int64_t(p.utc)-q.arr(j)));break;}}
    }
    void fit(const RunPlan& q,const RideSession& ride,const TunnelAnchor& a){
        *this={};unsigned i=0,j=0;
        // Merge actual events and sparsely sampled positions once. Station timing takes priority at the same epoch.
        while(i<ride.events.n || j<ride.trail.n){
            if(i<ride.events.n && (j==ride.trail.n || ride.events.items[i].utc<=ride.trail.points[j].utc)){
                auto e=ride.events.items[i++];int k=q.eventCall(e);
                if(k>=0 && e.utc<=a.fix.utc)observation(e.utc,float(int64_t(e.utc)-(e.departure?q.dep(k):q.arr(k))),12);
            }else{auto p=ride.trail.points[j++];if(p.utc<a.fix.utc)position(q,p);}
        }
        position(q,a.fix);
    }
};
// The picker can outlive a separate speed anchor. Recover a real timed position or station event
// from the same ride. Reconstruct its original device tick, even if the rider picks the train later.
inline TunnelAnchor measuredAnchor(const Timetable& tt,const RideSession& ride,TunnelAnchor live,uint32_t now){
    if(live.fix.utc || ride.fromCall() || !ride.started || !ride.lastUtc || (ride.displayTrain().run<0 && !ride.coast.n))return live;
    auto p=ride.position.utc?ride.position:ride.compared;uint32_t station=0;float mps=NAN;
    if(ride.events.n){auto e=ride.events.items[ride.events.n-1];auto stop=ride.tableAnchor(tt,e.station);
        if(stop && e.utc>=p.utc){p={e.utc,stop->chain,0,e.departure?0u:e.station};
            if(!e.departure){station=e.station;mps=0;}}}
    if(!p.utc || p.utc>ride.lastUtc)return {};
    auto elapsed=ride.elapsed(now);if(elapsed<ride.datedAt)return {};
    uint64_t age=elapsed-ride.datedAt+uint64_t(ride.lastUtc-p.utc)*1000;
    if(age>21600000)return {};
    return {p,now-uint32_t(age),station,0,mps,std::max(12.f,p.spread)};
}
struct RailEstimate {Forecast point{};float positionSpread=0,speedSpread=0,clockSpread=0;bool speedKnown=false;float measuredLag=NAN;bool pastEnd=false;DepartureBelief departure{};unsigned fades=0;float shift=0;};
// Signed prior-predictive residuals. Use an actual receiver epoch only, before updating the ride.
// A train can be predictably slow relative to its schedule: paceZ and speedZ answer different questions.
struct Innovation {bool ok=false;float along=NAN,positionZ=NAN,speedDelta=NAN,speedZ=NAN,paceZ=NAN;};
inline Innovation innovation(const RailEstimate& prior,float chain,float sigma,int dir,float doppler){
    const auto& f=prior.point;if(!f.ok || prior.pastEnd || !std::isfinite(chain) || chain<0 || !std::isfinite(sigma) || !(sigma>0) || (dir && f.dir!=dir))return {};
    Innovation out;out.ok=true;out.along=(chain-f.chain)*f.dir;
    out.positionZ=out.along/hypotf(prior.positionSpread,sigma);
    if(std::isfinite(doppler) && doppler>=0){out.speedDelta=doppler-f.speed;
        out.speedZ=out.speedDelta/hypotf(prior.speedSpread,1.f);
        out.paceZ=(doppler-f.scheduleMps)/hypotf(std::max(2.f,.18f*f.scheduleMps),1.f);}
    return out;
}
// One conditional distribution per dated train and departure phase.
// The motion coordinate z is shared across observations on a trajectory.
// An RF update reweights the same cells that a map query projects.
class RailFusion {
    struct Mode {
        RunKey key;DelayState lag;DepartureBelief departure;
        float weight=0,pace=NAN,cruise=0;bool signalStop=false;
        float spread(const TunnelAnchor& a,uint32_t age)const{
            return sqrtf((lag.at?lag.variance+DelayState::Drift*(a.fix.utc-lag.at):900.f)+DelayState::Drift*(age*.001f));
        }
    };
    Mode modes[CoastKeys::Limit]{};
    uint64_t tag=0;uint32_t revision=0,anchorAt=0,anchorUtc=0,checked=0;RunKey held{};
    StationHint hint;bool built=false,cached=false,partial=false;unsigned n=0,winner=0;RailEstimate envelope{};
    PositionDensity posterior;
    static Mode prior(RunKey key,const RunPlan& q,const RideSession& ride,const TunnelAnchor& a){
        Mode m;m.key=key;if(!a.fix.utc)return m;
        m.lag.fit(q,ride,a);m.pace=legPace(q,a);
        m.departure=departureBelief(q,a.fix,a.mps,a.sigma,a.paceFrom,a.station,&ride);
        m.signalStop=!m.departure.held() && a.mps>=0 && a.mps<1 && !a.station && !a.fix.stationOnly;
        for(unsigned i=0;i<q.n;++i){
            if(!(q.flags(i)&2) && fabsf(a.fix.chain-q.stop(i).chain)<=65)m.signalStop=false;
            if(i && (a.fix.chain-q.stop(i).chain)*(a.fix.chain-q.stop(i-1).chain)<=0 && q.arr(i)>q.dep(i-1))
                m.cruise=fabsf(q.stop(i).chain-q.stop(i-1).chain)/float(q.arr(i)-q.dep(i-1));
        }
        return m;
    }
    // Predict once for this time, then project the cells through running,
    // braking, waiting and departure. All paths use the actual UTC.
    struct Motion {
        float rate=0,correlated=0,independent=0;
        Motion(const Mode& m,const TunnelAnchor& a,uint32_t now){
            if(!a.fix.utc)return;
            float age=(now-a.at)*.001f,cruise=std::max(2.f,.18f*m.cruise);
            if(std::isfinite(m.pace))cruise=hypotf(cruise,.5f*fabsf(m.pace-m.cruise)*std::max(0.f,1-age/180));
            auto p=a.covariance(cruise).after(age,cruise);
            float sigma=sqrtf(std::max(.01f,p.xx));
            float travel=LegSpeed(m.cruise,a.mps,m.pace).at(age).metres;
            rate=std::max(0.f,sigma-a.sigma)/std::max(1.f,travel);
            correlated=p.xv/sigma;independent=std::max(0.f,p.vv-correlated*correlated);
        }
    };
    static Forecast trajectory(const RunPlan& q,const Mode& m,const StationHint& hint,const TunnelAnchor& a,
                               uint32_t now,bool alternate,float z,const Motion& move){
        if(!a.fix.utc){
            auto h=hint;h.lag-=int(lroundf(z*30));
            return forecastPhase(q,a,now,NAN,NAN,-1,false,0,&h);
        }
        float lag=m.lag.at?m.lag.seconds:NAN;
        bool waitHere=m.departure.held()!=alternate;
        float rate=std::clamp(1+z*move.rate,.02f,3.f),offset=waitHere?0:z*a.sigma;
        Forecast f;
        if(!m.signalStop || waitHere){
            f=forecastPhase(q,a,now,lag,m.pace,m.departure.call,waitHere,offset,nullptr,rate);
        }else{
            // After a measured stand between stations, marginalise a signal
            // hold with a 90 s mean. Some paths have yet to start moving.
            float wait=-90*logf(std::max(.00001f,.5f*erfcf(-z*.70710678f)));
            uint32_t ms=std::min(now-a.at,uint32_t(wait*1000));
            auto start=a;start.mps=NAN;
            f=forecastPhase(q,start,now-ms,lag,NAN,m.departure.call,false,offset,nullptr,rate);
            f.blend=false;if(ms==now-a.at)f.speed=0;
            f.delay+=int(lroundf(wait));
        }
        if(f.ok)f.chain=a.reachable(now,f.dir,waitHere).limit(f.chain);
        return f;
    }
    static void conditionPhase(const RunPlan& q,const Mode& m,const StationHint& hint,const TunnelAnchor& a,
                               PhasePosterior& state,const Fade& e,const RailPortals& map,int line){
        Motion enter(m,a,e.entry),exit(m,a,e.exit);
        auto update=[&](unsigned other){
            return PortalFactor::update(state.law[other],e,map,line,[&](uint32_t t,float z){
                return trajectory(q,m,hint,a,t,other,z,t==e.entry?enter:exit);
            });
        };
        // Bayes: weight each path by its observation likelihood and sum
        // over progress, then phase. Carry the train marginal in log space.
        float main=(1-state.other)*update(0);
        float other=state.other>0?state.other*update(1):0;
        float evidence=main+other;
        state.other=other/evidence;
        state.gain+=int(lroundf(600.f*logf(evidence)));
        if(evidence>1.005f)++state.fades;
    }
    static const PhasePosterior& conditional(const RideSession& ride,const Mode& m,const TunnelAnchor& a,PhasePosterior& base){
        if(ride.joint.fix==a.fix.utc)if(auto p=ride.joint.find(m.key))return *p;
        base.other=m.departure.alternative();return base;
    }
public:
    void reset(){built=cached=false;n=0;posterior.clear();}
    static void condition(const Timetable& tt,RideSession& ride,const TunnelAnchor& live,uint32_t now,
                          const RailRadio& rf,const RailPortals& map){
        auto a=measuredAnchor(tt,ride,live,now);
        auto& post=ride.joint;
        if(post.fix!=a.fix.utc)post.n=0;
        post.at=now;post.fix=a.fix.utc;
        auto fit=[&](RunKey key){
            if(key.run<0)return;
            auto q=tt.plan(key);if(!q.n || q.typical)return;
            auto m=prior(key,q,ride,a);
            auto x=post.get(key,m.departure.alternative());if(!x)return;
            // Each completed entrance/exit pair makes one update. Rebuild a
            // partial fade from the last completed state as its bracket grows.
            static_cast<PhasePosterior&>(*x)=x->completed;
            for(unsigned j=0;j<rf.count();++j){
                auto& e=rf.event(j);
                if((a.fix.utc && now-e.entry>now-a.at) || (x->observed && int32_t(e.entry-x->lastExit)<=0))continue;
                conditionPhase(q,m,ride.hint,a,*x,e,map,rf.line());
                if(e.complete){x->completed=*x;x->observed=true;x->lastExit=e.exit;}
            }
        };
        if(rf.count() || post.n){
            if(a.fix.utc && ride.started){
                for(unsigned j=0;j<ride.coast.n;++j)fit(ride.coast.keys[j]);
                if(!ride.coast.n)fit(ride.service.guess);
                if(!post.find(ride.reference()))fit(ride.reference());
            }else if(ride.fromCall() && ride.hint.line==rf.line())fit(ride.selected);
        }
        if(post.n)++ride.revision;
    }
    // Copy the actual distribution for this frame. A stale query gives no
    // data, so a new selection cannot display the preceding service's band.
    void describe(const Timetable& tt,const RideSession& ride,const TunnelAnchor& a,uint32_t now,PositionDensity& out)const{
        out.clear();
        if(!cached || !n || checked!=now || tt.tag!=tag || ride.revision!=revision || a.at!=anchorAt ||
           (!a.fix.utc && !hint.utcMs) || a.fix.utc!=anchorUtc || !sameRun(held,ride.displayTrain()))return;
        out=posterior;
    }
    Forecast ahead(const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,uint32_t now,uint32_t ms)const{
        if(!cached || !envelope.point.ok || !n || winner>=n || tt.tag!=tag || ride.revision!=revision)return {};
        auto a=measuredAnchor(tt,ride,live,now);if(a.at!=anchorAt || a.fix.utc!=anchorUtc)return {};
        auto& m=modes[winner];PhasePosterior base;auto& state=conditional(ride,m,a,base);
        bool other=state.other>.5f;
        auto p=trajectory(tt.plan(m.key),m,hint,a,now+ms,other,state.law[other].median(),Motion(m,a,now+ms));
        if(ride.displayTrain().run<0)p.next=-1;
        return p;
    }
    RailEstimate at(const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,uint32_t now){
        auto a=measuredAnchor(tt,ride,live,now);
        bool start=!a.fix.utc && ride.fromCall();
        if(!start && (!a.fix.utc || !ride.started))return {};
        auto ref=ride.reference(),display=ride.displayTrain();
        if(!built || tt.tag!=tag || ride.revision!=revision || a.at!=anchorAt || a.fix.utc!=anchorUtc || hint.utcMs!=(start?ride.hint.utcMs:0) ||
           !sameRun(held,display)){
            built=true;cached=false;tag=tt.tag;revision=ride.revision;anchorAt=a.at;anchorUtc=a.fix.utc;held=display;
            hint=start?ride.hint:StationHint{};
            auto& c=ride.coast;bool complete=c.n && c.n==ride.service.candidates;
            partial=ref.run<0 && !complete;
            n=ref.run>=0 || (partial && display.run>=0)?1:complete?c.n:0;
            int bestRank=INT32_MAX;
            if(ref.run<0 && !partial)for(unsigned j=0;j<n;++j)bestRank=std::min(bestRank,ride.ranked(c.keys[j],c.rank[j]));
            for(unsigned j=0;j<n;++j){
                auto key=ref.run>=0 || partial?display:c.keys[j];
                auto& m=modes[j];m=prior(key,tt.plan(key),ride,a);
                float diff=ref.run>=0 || partial?0:float(ride.ranked(key,c.rank[j]))-float(bestRank);
                m.weight=expf(-diff/600.f);
            }
        }
        if(!n)return {};
        if(cached && checked==now)return envelope;
        checked=now;cached=true;envelope={};posterior.clear();posterior.partial=partial;
        float best=-1,clock=0,v1=0,v2=0,stopped=0;
        for(unsigned j=0;j<n;++j){
            auto& m=modes[j];auto q=tt.plan(m.key);Motion move(m,a,now);
            PhasePosterior base;auto& state=conditional(ride,m,a,base);
            for(unsigned alt=0;alt<2;++alt){
                float weight=m.weight*(alt?state.other:1-state.other);if(!(weight>0))continue;
                auto& law=state.law[alt];
                auto path=[&](float z){return trajectory(q,m,hint,a,now,alt,z,move);};
                auto f=path(law.median());
                if(!f.ok){posterior.partial=true;continue;}
                bool preferred=display.run>=0?sameRun(display,m.key) && (alt==unsigned(state.other>.5f)):weight>best;
                if(preferred){
                    best=weight;winner=j;envelope.point=f;envelope.departure=m.departure;
                    if(m.departure.call>=0)envelope.departure.waiting=m.departure.held()?1-state.other:state.other;
                    envelope.fades=state.fades;envelope.shift=state.fades?float(f.delay-path(0).delay):0;
                    envelope.measuredLag=m.lag.at?m.lag.seconds:NAN;
                    envelope.pastEnd=f.next==int(q.n)-1 && f.platform && fabsf(f.chain-q.stop(q.n-1).chain)<1 &&
                        !start && int64_t(a.fix.utc)+(now-a.at)/1000>q.arr(q.n-1)+f.delay+120;
                }
                float x[MotionLaw::Cells+1],previous=0;bool wasStopped=false;
                for(int i=0;i<=MotionLaw::Cells;++i){
                    float z=MotionLaw::z(i);
                    auto sample=path(z);if(!sample.ok)sample=f;
                    x[i]=sample.chain;
                    // Ordered support, including flat stretches at stations.
                    if(i && (x[i]-x[i-1])*f.dir<0)x[i]=x[i-1];
                    float v=sample.speed;
                    if(f.blend && sample.blend)v=std::max(0.f,f.speed+move.correlated*(z-law.median()));
                    if(i){
                        float w=weight*law.mass(i-1);
                        v1+=w*(previous+v)/2;
                        v2+=w*((previous*previous+previous*v+v*v)/3+(sample.blend?move.independent:0));
                        stopped+=w*.5f*(int(wasStopped)+int(v<.5f));
                    }
                    previous=v;wasStopped=v<.5f;
                }
                posterior.project(m.key,x,law,weight,f.dir,f.platform,alt);
                clock+=weight*m.spread(a,start?0:now-a.at);
            }
        }
        if(best<0 || !posterior.total){envelope={};return envelope;}
        auto& f=envelope.point;
        f.chain=posterior.median();
        if(display.run<0)f.next=-1;
        envelope.positionSpread=posterior.spread(f.chain);
        envelope.clockSpread=clock/posterior.total;
        envelope.speedSpread=sqrtf(std::max(0.f,(v2-2*f.speed*v1)/posterior.total+f.speed*f.speed));
        float hold=stopped/posterior.total;
        envelope.speedKnown=!posterior.partial && !envelope.pastEnd && (hold<.15f || hold>.85f) &&
            envelope.speedSpread<=std::max(6.f,.30f*f.speed);
        return envelope;
    }
};
}
