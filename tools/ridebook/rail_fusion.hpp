// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "tunnel_forecast.hpp"
#include "rail_density.hpp"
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
            observation(p.utc,float(x.seconds),noise);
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
    return {p,now-uint32_t(age),station,0,mps};
}
struct RailEstimate {Forecast point{};float positionSpread=0,speedSpread=0,clockSpread=0;bool speedKnown=false;float measuredLag=NAN;bool pastEnd=false;DepartureBelief departure{};};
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
// A small bank of conditional trajectories on ONE measured line. A candidate is a whole dated train,
// including running and platform phases. Keep the representative on one actual path through a station.
class RailFusion {
    struct Mode {RunKey key;DelayState lag;DepartureBelief departure;float weight=0,pace=NAN,within=-1;bool signalStop=false;};Mode modes[CoastKeys::Limit]{};
    uint64_t tag=0;uint32_t revision=0,anchorAt=0,anchorUtc=0,checked=0;RunKey held{},shadow{};
    StationHint hint;bool built=false,cached=false,partial=false;unsigned n=0,winner=0;RailEstimate envelope{};
    Forecast phase(const Timetable& tt,unsigned j,const TunnelAnchor& a,uint32_t now,bool alternate=false,float advance=0)const{
        auto& m=modes[j];auto q=tt.plan(m.key);float lag=m.lag.at?m.lag.seconds:NAN;
        if(hint.utcMs)return forecastPhase(q,a,now,lag,NAN,-1,false,advance,&hint);
        bool waitHere=m.departure.held()!=alternate;
        if(!m.signalStop || waitHere)return forecastPhase(q,a,now,lag,m.pace,m.departure.call,waitHere,advance);
        // A measured stand between calls has an unknown release time. E[min(hold,t)] for an
        // exponential hold is tau*(1-exp(-t/tau)). The derivative gives the moving probability.
        float age=(now-a.at)*.001f,moving=-expm1f(-age/90.f),wait=90.f*moving;
        auto start=a;start.mps=NAN;auto f=forecastPhase(q,start,now-uint32_t(std::min(float(now-a.at),wait*1000)),lag,NAN,m.departure.call,false,advance);
        f.blend=false;f.speed*=moving;f.delay+=int(lroundf(wait));return f;
    }
public:
    // Inspect the same paths and weights that produced the uncertainty envelope.
    // A redraw or debug query leaves the model and the measured ride untouched.
    void describe(const Timetable& tt,const RideSession& ride,const TunnelAnchor& a,uint32_t now,PositionDensity& out)const{
        if(!cached || !n || tt.tag!=tag || ride.revision!=revision || a.at!=anchorAt ||
           (!a.fix.utc && !hint.utcMs) || a.fix.utc!=anchorUtc || !sameRun(held,ride.displayTrain()) || !sameRun(shadow,ride.tunnelGuess))return;
        out.partial=partial;
        for(unsigned j=0;j<n;++j){
            auto& m=modes[j];if(m.within<0)continue;
            auto p=phase(tt,j,a,now);if(!p.ok)continue;
            float other=m.departure.alternative();
            if(other>.0001f){
                auto alt=phase(tt,j,a,now,true);
                if(alt.ok)out.add(m.key,alt.chain,m.within,m.weight*other,alt.platform,true);
                else other=0;
            }else other=0;
            out.add(m.key,p.chain,m.within,m.weight*(1-other),p.platform);
        }
    }
    // Read the current representative trajectory at a later tick. Keep the live cache and observations intact.
    Forecast ahead(const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,uint32_t now,uint32_t ms)const{
        if(!cached || !envelope.point.ok || !n || winner>=n || tt.tag!=tag || ride.revision!=revision)return {};
        auto a=measuredAnchor(tt,ride,live,now);if(a.at!=anchorAt || a.fix.utc!=anchorUtc)return {};
        auto p=phase(tt,winner,a,now+ms);if(ride.displayTrain().run<0)p.next=-1;return p;
    }
    RailEstimate at(const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,uint32_t now){
        auto a=measuredAnchor(tt,ride,live,now);
        bool start=!a.fix.utc && ride.fromCall();
        if(!start && (!a.fix.utc || !ride.started))return {};
        auto ref=ride.reference(),display=ride.displayTrain(),radio=ride.tunnelGuess;
        if(!built || tt.tag!=tag || ride.revision!=revision || a.at!=anchorAt || a.fix.utc!=anchorUtc || hint.utcMs!=(start?ride.hint.utcMs:0) ||
           !sameRun(held,display) || !sameRun(shadow,radio)){
            built=true;cached=false;tag=tt.tag;revision=ride.revision;anchorAt=a.at;anchorUtc=a.fix.utc;held=display;shadow=radio;
            hint=start?ride.hint:StationHint{};
            auto& c=ride.coast;bool complete=c.n && c.n==ride.service.candidates;
            partial=ref.run<0 && !complete;
            n=ref.run>=0 || (partial && display.run>=0)?1:complete?c.n:0;
            for(unsigned j=0;j<n;++j){auto& m=modes[j];m.key=ref.run>=0 || partial?display:c.keys[j];
                if(start){m={};m.key=display;m.weight=1;continue;}
                auto plan=tt.plan(m.key);m.lag.fit(plan,ride,a);m.pace=legPace(plan,a);
                m.departure=departureBelief(plan,a.fix,a.mps,a.sigma,a.paceFrom,a.station,&ride);
                m.signalStop=!m.departure.held() && a.mps>=0 && a.mps<1 && !a.station && !a.fix.stationOnly;
                for(unsigned i=0;m.signalStop && i<plan.n;++i)if(!(plan.flags(i)&2) && fabsf(a.fix.chain-plan.stop(i).chain)<=65)m.signalStop=false;
                // A broad likelihood for the existing measurement ranking. Limit a tunnel vote to 2:1.
                float diff=ref.run>=0 || partial?0:float(c.rank[j])-float(c.rank[0]);
                Support service{-std::clamp(diff/600.f,0.f,6.f)};
                if(sameRun(m.key,radio))service.favour(2);
                m.weight=service.weight();}
        }
        if(!n)return {};
        if(!cached || now-checked>=1000){
            checked=now;cached=true;envelope={};float weight=0,best=-1,ps=0,vs=0,clock=0;
            Forecast centre[CoastKeys::Limit];float posVar[CoastKeys::Limit],speedVar[CoastKeys::Limit];bool ended[CoastKeys::Limit]{},motionClear=!partial;
            const uint32_t age=start?0:now-a.at;
            for(unsigned j=0;j<n;++j){auto& m=modes[j];const auto q=tt.plan(m.key);auto& f=centre[j];m.within=-1;f=phase(tt,j,a,now);
                if(!f.ok){if(sameRun(m.key,display))return {};motionClear=false;continue;}
                float sigma=sqrtf((m.lag.at?m.lag.variance+DelayState::Drift*(a.fix.utc-m.lag.at):900.f)+DelayState::Drift*(age*.001f));
                if(m.signalStop){float released=-expm1f(-float(age)/90000.f);sigma=hypotf(sigma,90*released);
                    if(m.weight>.15f && released>.08f && released<.92f)motionClear=false;}
                uint32_t dt=start?30000u:uint32_t(std::min(float(age),1000.f*sigma));
                auto lo=phase(tt,j,a,now-dt),hi=phase(tt,j,a,now+dt,false,dt/1000.f);
                if(!lo.ok || !hi.ok){lo=hi=f;motionClear=false;}
                float ds=.5f*fabsf(hi.chain-lo.chain),dv=std::max(fabsf(f.speed-lo.speed),fabsf(f.speed-hi.speed));
                float sec=age*.001f,runSigma=std::max(2.f,.18f*f.scheduleMps);
                // A sustained mismatch makes the release time of a restriction uncertain.
                if(!f.platform && std::isfinite(m.pace))runSigma=hypotf(runSigma,.5f*fabsf(m.pace-f.scheduleMps)*std::max(0.f,1-sec/180));
                float runningNoise=f.platform?0:runSigma*std::min(1.f,sec/30);
                float spread=runningNoise*std::min(sec,90.f);
                posVar[j]=ds*ds+(start?120.f*120.f:a.sigma*a.sigma)+spread*spread;speedVar[j]=dv*dv+runningNoise*runningNoise+1;weight+=m.weight;clock+=m.weight*sigma;
                m.within=sqrtf(posVar[j]);
                // Spread about the displayed path. The other phase can stay plausible after the
                // published departure, even when both trajectories now predict a moving train.
                float other=m.departure.alternative();
                if(other>.0001f){
                    auto alt=phase(tt,j,a,now,true);
                    if(alt.ok){
                        float dx=f.chain-alt.chain,v=f.speed-alt.speed;
                        posVar[j]+=other*dx*dx;speedVar[j]+=other*v*v;
                        if(m.weight*other>.15f && f.platform!=alt.platform)motionClear=false;
                    }
                }
                if(sameRun(m.key,display) || (display.run<0 && best<m.weight)){winner=j;best=m.weight;}
                if(f.next==int(q.n)-1 && f.platform && fabsf(f.chain-q.stop(q.n-1).chain)<1 &&
                    !start && int64_t(a.fix.utc)+age/1000>q.arr(q.n-1)+f.delay+120){motionClear=false;ended[j]=true;
                    // The timetable path ends here. The train could have continued into another section.
                    float beyond=float(int64_t(a.fix.utc)+age/1000-q.arr(q.n-1)-f.delay-120)*12;posVar[j]+=beyond*beyond;m.within=hypotf(m.within,beyond);}
                if(m.weight>.15f && (lo.platform!=hi.platform || f.platform!=lo.platform))motionClear=false;
            }
            if(best<0 || !weight)return {};
            for(unsigned j=0;j<n;++j){if(!centre[j].ok)continue;
                float ds=centre[j].chain-centre[winner].chain,dv=centre[j].speed-centre[winner].speed;
                if(display.run<0 && (fabsf(ds)>75 || fabsf(dv)>2.5f || centre[j].platform!=centre[winner].platform))return {};
                ps+=modes[j].weight*(ds*ds+posVar[j]);vs+=modes[j].weight*(dv*dv+speedVar[j]);
                if(modes[j].weight>.15f && centre[j].platform!=centre[winner].platform)motionClear=false;}
            envelope={centre[winner],sqrtf(ps/weight),sqrtf(vs/weight),clock/weight,false};
            envelope.pastEnd=ended[winner];envelope.departure=modes[winner].departure;
            if(modes[winner].lag.at)envelope.measuredLag=modes[winner].lag.seconds;
            envelope.speedKnown=motionClear && envelope.speedSpread<=std::max(6.f,.30f*centre[winner].speed);
            // A broad position on one long running leg can still have a useful speed.
        }
        auto result=envelope;
        if(result.point.ok){result.point=phase(tt,winner,a,now);if(display.run<0)result.point.next=-1;}
        return result;
    }
};
}
