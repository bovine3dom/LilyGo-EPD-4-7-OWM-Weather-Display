// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "tunnel_forecast.hpp"
#include "rail_density.hpp"
#include "portal_factor.hpp"
#include "rail_signals.hpp"
namespace ridebook {
// The picker can outlive a separate speed anchor. Recover a real timed position or station event
// from the same ride. Reconstruct its original device tick, even if the rider picks the train later.
inline TunnelAnchor measuredAnchor(const Timetable& tt,const RideSession& ride,TunnelAnchor live,uint32_t now){
    // The rider's call remains a time observation when the last measured
    // direction belongs to the arriving train on a departure-only section.
    if(ride.fromCall() && live.fix.utc && !onRun(tt.plan(ride.selected),live))return {};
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
struct RailEstimate {Forecast point{};float positionSpread=0,speedSpread=0,clockSpread=0;bool speedKnown=false;float measuredLag=NAN;bool pastEnd=false;DepartureBelief departure{};unsigned reports=0,views=0;float shift=0;bool scheduleOnly=false;float nearby=NAN;
    PlatformTracks::Point platformPoint{};
    unsigned trackCount=0;float trackProbability=1;
    float meanSpeed=NAN; // marginal over all running and waiting paths (m/s)
    bool precise()const{return !pastEnd && nearby>=.90f && trackProbability>=.90f;}
};
// The cells belong to this bank until the next query or reset.
struct RailQuery {
    RailEstimate estimate;
    const PositionDensity* density;
    bool valid()const{return estimate.point.ok && density && density->n && density->total>0;}
};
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
// Immutable hourly loads and optional local timing on one dated window.
struct MeetService {
    uint64_t tag;
    RunKey key;
    const uint8_t* exposure;
    unsigned legs;
    const uint8_t* timing=nullptr;
};
// Keep these parameters fixed for the lifetime of a trajectory bank.
// Apply the same process law during every RF update and projection.
struct MotionNoise {
    float fraction=.18f,seconds=RailCovariance::Tau;
    SignalStrip signals{};const MeetService* meets=nullptr;
    SpeedMemory memory{};
    float clearanceScale=1;
    float observedStand=0,stopSigma=0;
    MotionResponse response{};
    ClockNoise clock{};
    ViewNoise view{};
    DwellNoise dwell{};
    const DarwinPrior* darwin=nullptr;
    Disruption disruption{};
};
// Use the very same configuration on the card and in the paired replay.
// Only a measured anchor gets the wider running process. Keep the prior
// for a station-only start until we have observations for that case.
constexpr MotionNoise fieldMotion(){
    MotionNoise n;
    n.memory={90,120};
    n.response.scatter={3,3,10};
    n.response.mapError=.01f;
    n.response.standWeight=1;
    n.response.rateSigma=.54f;
    n.response.platformM=100;
    n.stopSigma=30;
    n.dwell.probability={.09f,.23f,900};
    n.dwell.future=.5f;
    return n;
}
// One conditional distribution per dated train and departure phase.
// The motion coordinate z is shared across observations on a trajectory.
// An RF update reweights the same cells that a map query projects.
class RailFusion {
    MotionNoise noise;
    struct Mode {
        RunKey key;DelayState lag;DelayProfile clock;DepartureBelief departure;
        TrackTable platforms{};
        const MeetService* meets=nullptr;
        float stand=0;
        bool boarding=false;
        LegSpeed reference{0,0,0};int leg=-1;
        float weight=0,pace=NAN,cruise=0,entryLimit=INFINITY,target=NAN,stay=-1;TrafficLaw traffic;
        float releaseCov=0,throughRank=1,overrun=0,stopMass=1,holdScale=1,holdShape=2;
        float conflict=0,physicalLimit=INFINITY,drift=DelayState::Drift;
        LegSpeed alternative{0,0,0};
        float spread(const TunnelAnchor& a,uint32_t age)const{
            float since=lag.at?float(a.fix.utc-lag.at):0;
            return hypotf(clock.scale,sqrtf(drift*(since+age*.001f)));
        }
    };
    Mode modes[CoastKeys::Limit]{};
    uint64_t tag=0;uint32_t revision=0,anchorAt=0,anchorUtc=0,checked=0;RunKey held{};
    StationHint hint;bool built=false,cached=false,partial=false;unsigned n=0,winner=0;RailEstimate envelope{};
    PositionDensity posterior;
    CellSpeeds speeds;
    // A speed through a restriction and an open-line cruising speed
    // are different observations. Compare elapsed times over the exact
    // stretch we just measured, including ramps and changes of limit.
    static void running(Mode& m,const RunPlan& q,const TunnelAnchor& a,const ServicePace& earlier,SpeedMemory memory){
        auto& leg=m.reference;
        if(!q.limits || !(a.mps>0 && leg.goal>0) || a.station || a.fix.stationOnly)return;
        float start=q.stop(m.leg).chain,done=q.direction()*(a.fix.chain-start);
        if(done<=0 || done>=leg.span)return;
        // Express the timetable prior and both observations in units
        // of planned cruise. The two measurements use disjoint legs.
        float precision=1/(.18f*.18f),shift=0;
        bool interval=m.pace>0;
        bool previous=earlier.at && sameRun(earlier.key,m.key) && earlier.at<a.fix.utc &&
            (!std::isfinite(earlier.chain) || (start-earlier.chain)*q.direction()>=0);
        if(!interval && !previous)return;
        auto at=leg.passage(done);
        // A slow feeder gives little information about a distant express
        // section. Look ahead by the lifetime of the pace observation.
        float horizon=done+(interval?m.pace:a.mps)*memory.pace;
        float soon=leg.passage(horizon).mps;
        float missing=std::max(0.f,1-std::max(at.mps,soon)/leg.goal);
        if(previous && earlier.speed>leg.goal){
            // Treat a lower recorded maximum as censored: the train could
            // have been speed-limited. Forget the evidence gradually.
            float delta=earlier.speed/leg.goal-1;
            float w=1/(.01f*(1+(a.fix.utc-earlier.at)/1800.f)+missing*missing+delta*delta*.25f);
            shift+=w*std::min(delta,.5f);precision+=w;
        }
        if(interval){
            float dt=a.fix.utc-a.paceFrom.utc,metres=dt*m.pace;
            if(done<metres-.1f)return;
            float ratio=(at.seconds-leg.timeTo(done-metres))/dt;
            // P(already at cruise) from the current velocity uncertainty.
            // When the measured speed already exceeds the planned peak,
            // use it directly instead of scaling up from a slower approach.
            float v=std::min(a.mps,m.pace+.5f*TrainRates::Power*dt);
            float direct=.5f*erfcf(.70710678f*(leg.goal-v)/sqrtf(std::max(.25f,a.speedVar)));
            float change=(1-direct)*(ratio-1)+direct*std::max(0.f,v/leg.goal-1);
            // 10% timing scatter over 40 s, plus endpoint uncertainty.
            float error2=a.sigma*a.sigma+a.paceFrom.spread*a.paceFrom.spread;
            float w=(1-m.traffic.slow)/(error2/(metres*metres)+.4f/dt+missing*missing);
            shift+=w*std::clamp(change,-.5f,.5f);precision+=w;
            m.target=leg.goal*(1+shift/precision);
            m.pace+=(w/precision)*(m.target-m.pace);
        }else if(shift>0)m.target=leg.goal*(1+shift/precision);
    }
    // A stationary receiver at the boarding call observes that departure
    // is still ahead. Condition the rider's distribution on this lower
    // bound. Treating the fix as a departure time erases long delays.
    static bool boardingClock(Mode& m,const RunPlan& q,const RideSession& ride,const TunnelAnchor& a){
        auto& h=ride.hint;
        if(h.relation!=Relation::Here || h.board>=q.n || h.call!=h.board || !departureRule(q,h.board).utc)return false;
        auto& stop=q.stop(h.board);
        if((a.station && a.station!=stop.id) || (a.fix.stationOnly && a.fix.stationOnly!=stop.id) ||
           !(a.mps<1 || (!std::isfinite(a.mps) && (a.station || a.fix.stationOnly))) ||
           fabsf(a.measured()-stop.chain)>315)return false;
        for(unsigned j=ride.events.n;j;--j){
            auto e=ride.events.items[j-1];if(e.utc<h.observed)break;
            if(e.utc<=a.fix.utc && e.departure && e.station==stop.id)return false;
        }
        float left=h.delay.before(int(a.fix.utc-q.dep(h.board)));
        if(left>=1)return false;
        for(int i=0;i<=MotionLaw::Cells;++i)
            m.clock.lag[i]=h.delay.quantile(1-(1-left)*MotionLaw::normal(i));
        m.clock.measure();
        m.lag.at=a.fix.utc;m.lag.seconds=m.clock.median();
        m.lag.platform.call=int(h.board);
        m.departure={int(h.board),1,1};
        m.boarding=true;
        return true;
    }
    static Mode prior(RunKey key,const RunPlan& q,const RideSession& ride,const TunnelAnchor& a,
                      const MotionNoise& noise,uint64_t tag){
        Mode m;m.key=key;m.drift=noise.clock.drift;
        auto load=noise.meets;
        if(load && load->tag==tag && sameRun(load->key,key) && q.n>1 && load->legs==q.n-1)
            m.meets=load;
        if(!a.fix.utc){
            // Project the independent running noise onto the same ordered
            // cells as the rider's release clock. Cache cov(z, -delay).
            auto& d=ride.hint.delay;
            if(d.valid())for(int i=0;i<MotionLaw::Cells;++i){
                float a=MotionLaw::z(i),b=MotionLaw::z(i+1);
                float p=MotionLaw::normal(i),r=MotionLaw::normal(i+1);
                float x=d.centre-d.quantile(1-p),y=d.centre-d.quantile(1-r);
                m.releaseCov+=(r-p)*((2*a+b)*x+(a+2*b)*y)/6;
            }
            // A Previous/Next report brackets progress at the time the
            // rider made it. Condition the prior once, before applying RF
            // or projecting future frames, so fast paths cannot pass that
            // call before the report. Timing points can lie inside the leg.
            auto h=ride.hint;
            if(d.valid() && h.relation!=Relation::Here && h.board<h.end && h.end<q.n){
                unsigned next=h.board+1;
                while(next<h.end && (q.flags(next)&2))++next;
                if(h.observed)h.utcMs=int64_t(h.observed)*1000;
                h.at=0;
                Motion move(m,a,0,noise,ride.events);
                auto within=[&](float z){
                    auto f=trajectory(q,m,h,a,0,false,z,move);
                    return f.ok && (f.chain-q.stop(next).chain)*q.direction()<0;
                };
                float lo=MotionLaw::z(0),hi=MotionLaw::z(MotionLaw::Cells);
                if(!within(hi) && within(lo)){
                    for(int i=0;i<14;++i){
                        float mid=(lo+hi)*.5f;
                        if(within(mid))lo=mid;else hi=mid;
                    }
                    m.throughRank=MotionLaw::percentile(lo);
                }
            }
            return m;
        }
        if(auto fit=ride.coast.fit(key,a.fix.utc))m.lag=*fit;
        else{
            auto p=a.fix;p.mps=a.mps;p.spread=a.sigma;
            m.lag.fit(q,ride.events,ride.trail,p,a.paceFrom,a.station,noise.clock);
        }
        m.pace=legPace(q,a);
        // A rail measurement now supplies position. Keep the rider's
        // earlier delay as one uncertain observation of the service clock.
        const auto& h=ride.hint;
        if(ride.fromCall() && sameRun(key,h.key) && h.delay.valid() && h.observed && h.observed<=a.fix.utc){
            if(boardingClock(m,q,ride,a))return m;
            m.lag.platform={};
            float v=std::max(1.f,h.delay.variance())+m.drift*(a.fix.utc-h.observed);
            if(m.lag.at){
                float prior=m.lag.variance+m.drift*(a.fix.utc-m.lag.at);
                float gain=prior/(v+prior);
                m.lag.seconds+=gain*(h.delay.mean()-m.lag.seconds);
                m.lag.variance=prior*(1-gain);
            }else{m.lag.seconds=h.delay.mean();m.lag.variance=v;}
            m.lag.at=a.fix.utc;
        }
        m.lag.integrate(&m.clock,noise.clock);
        m.departure=m.lag.departure;
        // A measured stand can outlast the planned dwell. Early
        // arrivals can wait for the public departure without disruption.
        m.overrun=noise.observedStand;
        auto& response=noise.response;
        auto& stand=ride.traffic.pause;
        if(response.standWeight>0 && stand.last==a.fix.utc){
            m.overrun=stand.seconds;
            m.stopMass=std::min(1.f,stand.probability*response.standWeight);
            m.holdScale=response.standScale;m.holdShape=response.standShape;
        }
        const float elapsedStand=m.overrun;
        m.stand=elapsedStand;
        bool soft=response.platformM>0;
        bool open=!m.departure.held() && m.lag.platform.call<0 && a.mps>=0 && (soft || a.mps<18) && !a.station && !a.fix.stationOnly;
        float onLine=1;
        for(unsigned i=0;i<q.n;++i){
            float distance=fabsf(a.fix.chain-q.stop(i).chain);
            float near=q.flags(i)&2?0:soft?response.station(distance,a.sigma):float(distance<=315);
            if(soft)onLine=std::min(onLine,1-near);
            else if(!(q.flags(i)&2) && distance<=65)open=false;
            if(m.overrun>0 && near>0){
                float late=float(int64_t(a.fix.utc)-departureRule(q,i).utc);
                // Nearby stop references can overlap. Allow the longer
                // planned dwell once, rather than adding the two dwells.
                float excess=elapsedStand-dwell(q,i);
                float extra=std::max(0.f,std::min({elapsedStand,excess,late}));
                m.overrun=std::min(m.overrun,near*extra+(1-near)*elapsedStand);
            }
            if(i && (a.fix.chain-q.stop(i).chain)*(a.fix.chain-q.stop(i-1).chain)<=0 && q.arr(i)>q.dep(i-1)){
                float limit=q.ceiling(a.fix.chain);
                m.leg=i-1;m.reference=q.profile(i-1);
                // Keep the reachable window consistent with the first
                // braking curve, even after the platform dwell ends.
                m.physicalLimit=q.flags(i)&2?LegSpeed::Top:sqrtf(2*LegSpeed::MaxBrake*fabsf(q.stop(i).chain-a.fix.chain));
                m.entryLimit=std::min(limit,m.physicalLimit);
                if(q.limits){
                    m.conflict=response.conflict(a.mps,limit,a.speedVar);
                    if(m.conflict>0){
                        auto plain=q;plain.limits=nullptr;
                        m.alternative=plain.profile(i-1);
                    }
                }
            }
        }
        if(m.leg>=0){
            float done=(a.fix.chain-q.stop(m.leg).chain)*q.direction();
            // The first few metres beyond the station reference can
            // still be on the platform. Keep both phases after the
            // advertised time when the antenna fixes stay together.
            if(m.leg>0 && (soft?m.lag.platform.call<0:done<=120) && !a.station && !a.fix.stationOnly &&
               m.departure.call<0 && departureRule(q,m.leg).utc && q.dep(m.leg)<=a.fix.utc){
                float span=0;
                float waiting=0;
                if(!soft)waiting=ride.traffic.standing(a.fix.utc,a.mps,done,span);
                else if(stand.last==a.fix.utc){
                    span=stand.seconds;waiting=response.waiting(stand,done,a.sigma);
                }
                if(waiting>0){
                    m.departure={m.leg,waiting,1};m.lag.platform={};
                    m.stay=std::max(0.f,dwell(q,m.leg)-span);
                    if(!soft)open=false;
                }
            }
            if(open){
                float site=noise.signals.proximity(a.fix.chain,q.direction(),a.mps,a.sigma);
                m.traffic.fit(ride.traffic,a.fix.utc,a.mps,m.reference.passage(done).mps,site);
                m.traffic.slow*=onLine;m.traffic.held*=onLine;
                m.traffic.lifetime*=noise.clearanceScale;
                if(noise.disruption.clearance)
                    m.traffic.lifetime*=1+noise.disruption.clearance*noise.disruption.anchored;
            }
            running(m,q,a,ride.running,noise.memory);
            m.cruise=std::min(std::isfinite(m.target)?m.target:m.reference.goal,q.ceiling(a.fix.chain));
        }
        return m;
    }
    // Predict once for this time, then project the cells through running,
    // braking, waiting and departure. All paths use the actual UTC.
    struct Motion {
        float rate=0,correlated=0,independent=0;
        float fraction=0,tau=0,stopSigma=0;
        bool relative=false;
        SpeedMemory memory;
        const DwellNoise& dwell;
        const Disruption& disruption;
        RunProgress running;
        Motion(const Mode& m,const TunnelAnchor& a,uint32_t now,const MotionNoise& noise,const Evidence& events):
            memory(noise.memory),dwell(noise.dwell),disruption(noise.disruption),running{noise.darwin,&events}{
            if(!a.fix.utc){fraction=noise.fraction;tau=noise.seconds;return;}
            stopSigma=noise.stopSigma;
            memory.speed=std::min(memory.pace,memory.speed*noise.response.speedMemory(a.mps));
            float age=(now-a.at)*.001f,cruise=std::max(2.f,noise.fraction*noise.response.scatter(a.mps)*m.cruise);
            if(std::isfinite(m.pace))cruise=hypotf(cruise,.5f*fabsf(m.pace-m.cruise)*std::max(0.f,1-age/180));
            auto p=a.covariance(cruise).after(age,cruise,noise.seconds);
            float sigma=sqrtf(std::max(.01f,p.xx));
            float travel=LegSpeed(m.cruise,a.mps,m.pace,memory).at(age).metres;
            float movement=std::max(0.f,sigma-a.sigma);
            relative=noise.response.rateSigma>0;
            // Combine the displacement scale and the running prior in
            // precision space. A stationary fix says little about cruise.
            rate=movement/(relative?hypotf(std::max(1.f,travel),movement/noise.response.rateSigma):
                                    std::max(1.f,travel));
            correlated=p.xv/sigma;independent=std::max(0.f,p.vv-correlated*correlated);
        }
        float multiplier(float progress)const{
            float x=progress*rate;
            if(!relative)return std::clamp(1+x,.02f,3.f);
            // exp(asinh(x)): positive, unit slope at zero, reciprocal
            // tails. A slow cell retains a plausible running speed.
            float ratio=hypotf(1,x)+fabsf(x);
            return x<0?1/ratio:ratio;
        }
        // In timetable seconds the cruise speed is one. A platform report
        // anchors the position. Between calls only the release clock is
        // known: include running error accumulated BEFORE the report.
        float runningRate(const StationHint& h,const RunPlan& q,uint32_t now,float z,float cov)const{
            if(!fraction || !z || h.board>=q.n)return 1;
            auto utc=h.clock(now);
            float run=(utc-1000*(q.dep(h.board)+h.lag))*.001f;
            float age=run;
            if(h.relation==Relation::Here)
                age=std::min(run,(utc-(h.observed?int64_t(h.observed)*1000:h.utcMs))*.001f);
            if(!(age>0))return 1;
            float variance=RailCovariance{0,0,0}.after(age,fraction,tau).xx;
            // Var(-delay + z*b) = Var(delay) + 2*cov*b + b².
            // Match the variance increment, rather than adding standard
            // deviations. Fit the resulting pace through the actual legs.
            float b=sqrtf(cov*cov+variance)-cov;
            float gain=std::min(z*b,float(SchedulePrior::Early+h.lag));
            return std::clamp(1+gain/run,.02f,3.f);
        }
    };
    // A public call fixes the time of a stop, but its coordinate can be
    // many car lengths from the antenna. Give each trajectory a persistent
    // stopping point. Warp both approach and release by the same amount;
    // a stopped path stays still. Taper to zero at the last measured fix.
    static float platformShift(const RunPlan& q,const Mode& m,const TunnelAnchor& a,
                               const Forecast& f,float z,float sigma){
        if(!(sigma>0) || !z || f.next<0)return 0;
        float range=10*sigma,weight=0;
        int previous=f.next-1;
        while(previous>=0 && (q.flags(previous)&2))--previous;
        for(int i:{previous,f.next}){
            if(i<0 || unsigned(i)>=q.n)continue;
            float centre=q.stop(i).chain,d=fabsf(f.chain-centre);
            if(d>=range)continue;
            // Keep the explicit cross-track distribution on mapped platforms.
            if(m.platforms.at(centre).count())continue;
            float reach=std::min(range,fabsf(a.measured()-centre));
            if(i)reach=std::min(reach,.5f*fabsf(q.stop(i-1).chain-centre));
            if(unsigned(i+1)<q.n)reach=std::min(reach,.5f*fabsf(q.stop(i+1).chain-centre));
            weight=std::max(weight,(reach-d)/range);
        }
        return f.dir*z*sigma*weight;
    }
    static Forecast trajectory(const RunPlan& q,const Mode& m,const StationHint& hint,const TunnelAnchor& a,
                               uint32_t now,bool alternate,float z,const Motion& move,CallTimes* events=nullptr){
        MeetHold meet;
        if(m.meets){meet.exposure=m.meets->exposure;meet.timing=m.meets->timing;}
        if(move.dwell.enabled()){
            meet.dwell=&move.dwell;
            meet.delay=std::max(0.f,a.fix.utc?m.clock.median():float(hint.lag));
            meet.stand=m.stand;
            meet.boarding=m.boarding;
        }
        if(!a.fix.utc && m.throughRank<1)z=MotionLaw{}.quantile(m.throughRank*MotionLaw::percentile(z));
        auto running=move.running;running.z=z;
        if(a.fix.utc && move.disruption.episodes.enabled())
            running.episode=move.disruption.episodes.draw(MotionLaw::percentile(z),move.disruption.predict(a.at));
        if(m.meets || meet.dwell)meet.quantile=MotionLaw::percentile(z);
        if(!a.fix.utc){
            auto h=hint;
            if(h.delay.valid())h.lag=h.delay.quantile(1-MotionLaw::percentile(z));
            else h.lag+=int(lroundf(SchedulePrior::quantile(1-MotionLaw::percentile(z))));
            // An early running path gains time on the way. A negative
            // boarding delay would violate the departure rule.
            float rate=h.delay.valid()?move.runningRate(h,q,now,z,m.releaseCov):1;
            if(h.lag<0 && h.board<q.n){
                float elapsed=(h.clock(now)-1000*q.dep(h.board))*.001f-h.lag;
                rate-=h.lag/std::max(120.f,elapsed);h.lag=0;
            }
            return forecastPhase(q,a,now,NAN,NAN,-1,false,0,&h,rate,false,false,meet,-1,nullptr,NAN,{},{},events,running);
        }
        // The fix locates the train now. Only the additional uncertainty
        // from motion follows the conditional clock. Use the same quantile
        // for distance, pace and release so a path cannot swap its delay.
        float lag=m.clock.sample(z);
        float progress=m.clock.scale>0?(m.clock.median()-lag)/m.clock.scale:z;
        int stop=m.lag.platform.call;
        bool waitHere=stop>=0 || m.departure.held()!=alternate;
        float rate=move.multiplier(progress),offset=waitHere?0:z*a.sigma;
        float hold=remainingHold(m.overrun,z,m.stopMass,m.holdScale,m.holdShape);
        // Couple the less restrictive leg to the fast end of the ordered
        // motion law. Portal and terrain updates can then change its mass.
        bool plain=m.conflict>0 && MotionLaw::percentile(z)>1-m.conflict;
        Forecast f;
        if(stop>=0){
            if(hold>0)lag=std::max(lag,float(a.fix.utc-q.dep(stop))+hold);
            f=forecastPhase(q,a,now,std::max(0.f,lag),NAN,stop,true,0,nullptr,rate,true,false,meet,-1,nullptr,NAN,{},{},events,running);
        }else if(waitHere && m.stay>=0){
            // The arrival time is uncertain. Draw the remaining dwell
            // and the clearance time on this same motion quantile.
            float p=std::max(.00001f,MotionLaw::percentile(z));
            float release=float(a.fix.utc-q.dep(m.departure.call))+(1-p)*m.stay-90*logf(p);
            if(hold>0)release=std::max(release,float(a.fix.utc-q.dep(m.departure.call))+hold);
            f=forecastPhase(q,a,now,release,NAN,m.departure.call,true,0,nullptr,rate,true,false,meet,-1,nullptr,NAN,{},{},events,running);
        }else{
            bool open=m.traffic.slow>0 && !waitHere;
            auto phase=open?m.traffic.phase(z):TrafficPhase{};
            if(hold>phase.seconds)phase={hold,true};
            f=forecastPhase(q,a,now,lag,m.pace,open?m.leg:m.departure.call,waitHere,offset,nullptr,rate,false,false,meet,m.leg,plain?&m.alternative:&m.reference,plain?NAN:m.target,phase,move.memory,events,running);
        }
        if(f.ok){
            float first=q.stop(0).chain,last=q.stop(q.n-1).chain;
            if(first==a.fix.chain)first-=f.dir*a.extent;
            f.chain+=platformShift(q,m,a,f,z,move.stopSigma);
            if(!f.platform)f.chain=a.reachable(now,f.dir,waitHere,plain?m.physicalLimit:m.entryLimit).limit(f.chain);
            f.chain=std::clamp(f.chain,std::min(first,last),std::max(first,last));
        }
        return f;
    }
    static void conditionPhase(const RunPlan& q,const Mode& m,const StationHint& hint,const TunnelAnchor& a,
                               RunTiming& state,const RadioSample& e,const RailPortals& map,int line,MotionNoise noise,const Evidence& events){
        Motion move(m,a,e.at,noise,events);
        auto report=e;
        if(a.fix.utc)report.weight*=noise.response.rf(a.mps,(e.at-a.at)*.001f);
        float keep=state.observed && e.memory>0?expf(-.001f*float(e.at-state.lastRf)/e.memory):0;
        PhaseLikelihood observation;
        for(unsigned other=0;other<2;++other)if(state.possible(other)){
            PortalFactor::score(observation.phase[other],state.reception[other],keep,report,map,line,[&](float z){
                return trajectory(q,m,hint,a,e.at,other,z,move);
            });
        }
        state.conditionAt(observation,e.at);
        ++state.reports;
    }
    static const PhasePosterior& conditional(const RideSession& ride,const Mode& m,const TunnelAnchor& a,PhasePosterior& base){
        if(ride.joint.fix==a.fix.utc)if(auto p=ride.joint.find(m.key))return *p;
        base.prior(m.departure.alternative());return base;
    }
public:
    RailFusion()=default;
    explicit RailFusion(MotionNoise tuning):noise(tuning){}
    // The service-free case has measured position, velocity and rail geometry,
    // but no phase clock. Propagate their joint covariance before projecting
    // the same probability cells used for scheduled travel. Clip the support
    // at physical endpoints; the mass arriving there stays at the endpoint.
    static void unassisted(PositionDensity& d,float centre,float speed,float age,RailCovariance p,
                           float weight,float low,float high){
        if(!std::isfinite(centre) || !std::isfinite(speed) || !(weight>0) ||
           !(p.xx>0 && p.vv>=0 && age>=0 && low<=centre && centre<=high))return;
        float spread=sqrtf(p.after(age,std::max(1.f,.18f*speed)).xx);
        if(!std::isfinite(spread))return;
        float x[MotionLaw::Cells+1];
        for(int i=0;i<=MotionLaw::Cells;++i)x[i]=std::clamp(centre+MotionLaw::z(i)*spread,low,high);
        d.project({},x,{},weight,1,false,false);
    }
    void reset(){built=cached=false;n=0;posterior.clear();}
    void reset(MotionNoise tuning){noise=tuning;reset();}
    MotionNoise tuning()const{return noise;}
    void disruption(Disruption next){noise.disruption=next;cached=false;}
    const CellSpeeds* velocities()const{return n==1 && cached && posterior.n?&speeds:nullptr;}
    static void condition(const Timetable& tt,RideSession& ride,const TunnelAnchor& live,uint32_t now,
                          const RailRadio& rf,const RailPortals& map,MotionNoise noise={}){
        conditionSeries(tt,ride,live,now,rf.recent(),map,noise);
    }
    static unsigned conditionSeries(const Timetable& tt,RideSession& ride,const TunnelAnchor& live,uint32_t now,
                                    RadioSeries rf,const RailPortals& map,MotionNoise noise){
        auto a=measuredAnchor(tt,ride,live,now);
        auto& post=ride.joint;
        if(post.fix!=a.fix.utc)post.n=0;
        post.fix=a.fix.utc;
        unsigned added=0;
        auto fit=[&](RunKey key){
            if(key.run<0)return;
            auto q=tt.plan(key);if(!q.n || q.typical)return;
            auto prev=post.find(key);
            // Preserve each active run's history across receiver gaps.
            // A new fix anchors the next trajectory. Its predecessor's
            // marginal likelihood has already entered the train score.
            unsigned j=0;
            for(;j<rf.n;++j){
                auto t=rf.event(j).at;
                if(now-t>rf.maxAge || (a.fix.utc && now-t>=now-a.at))continue;
                // The rider gives a platform at one instant. Backdating
                // the wait would attribute the previous trip's RF to it.
                if(!a.fix.utc && ride.hint.relation==Relation::Here &&
                   ride.hint.clock(t)<1000ll*ride.hint.observed)continue;
                if(prev && prev->observed && int32_t(t-prev->lastRf)<=0)continue;
                break;
            }
            if(j==rf.n)return;
            auto m=prior(key,q,ride,a,noise,tt.tag);m.platforms=tt.tracks;
            auto x=post.get(key,m.departure.alternative());if(!x)return;
            added=std::max(added,rf.n-j);
            for(;j<rf.n;++j){
                auto& e=rf.event(j);
                conditionPhase(q,m,ride.hint,a,*x,e,map,rf.line,noise,ride.events);
                x->observed=true;x->lastRf=e.at;
            }
        };
        if(rf.n && map.count(rf.line)){
            if(ride.selected.run>=0){
                if(a.fix.utc || (ride.fromCall() && ride.hint.line==rf.line))fit(ride.selected);
            }else if(a.fix.utc && ride.started){
                for(unsigned j=0;j<ride.coast.n;++j)fit(ride.coast.keys[j]);
                if(!ride.coast.n)fit(ride.service.guess);
                auto key=ride.reference();bool included=false;
                for(unsigned j=0;j<ride.coast.n;++j)included|=sameRun(ride.coast.keys[j],key);
                if(!included)fit(key);
            }
        }
        if(added){post.at=now;++ride.revision;}
        return added;
    }
    // Read the actual distribution for this frame. A stale query gives no
    // data, so a new selection cannot use the preceding service's band.
    const PositionDensity* current(const Timetable& tt,const RideSession& ride,const TunnelAnchor& a,uint32_t now)const{
        if(!cached || !n || checked!=now || tt.tag!=tag || ride.revision!=revision || a.at!=anchorAt ||
           (!a.fix.utc && !hint.utcMs) || a.fix.utc!=anchorUtc || !sameRun(held,ride.displayTrain()))return nullptr;
        return &posterior;
    }
    void describe(const Timetable& tt,const RideSession& ride,const TunnelAnchor& a,uint32_t now,PositionDensity& out)const{
        if(auto d=current(tt,ride,a,now))out=*d;
        else out.clear();
    }
    // Sample a phase of the current service clock without moving the cache
    // into the future. Preserve motion ranks across the proposed windows.
    template<unsigned Count,class Emit>
    bool preview(const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,uint32_t now,
                 uint32_t ms,bool other,Emit emit)const{
        auto a=measuredAnchor(tt,ride,live,now);
        if(n!=1 || !current(tt,ride,a,now))return false;
        auto& m=modes[0];PhasePosterior base;auto& state=conditional(ride,m,a,base);
        auto& law=state.law(other);auto q=tt.plan(m.key);
        Motion move(m,a,now+ms,noise,ride.events);
        float previous=0;
        for(unsigned i=0;i<Count;++i){
            auto f=trajectory(q,m,hint,a,now+ms,other,law.quantile((i+.5f)/Count),move);
            if(!f.ok)return false;
            if(i && (f.chain-previous)*f.dir<0)f.chain=previous;
            previous=f.chain;emit(f);
        }
        return true;
    }
    Forecast ahead(const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,uint32_t now,uint32_t ms)const{
        if(!cached || !envelope.point.ok || !n || winner>=n || tt.tag!=tag || ride.revision!=revision)return {};
        auto a=measuredAnchor(tt,ride,live,now);if(a.at!=anchorAt || a.fix.utc!=anchorUtc)return {};
        auto& m=modes[winner];PhasePosterior base;auto& state=conditional(ride,m,a,base);
        bool other=state.preferOther();
        auto p=trajectory(tt.plan(m.key),m,hint,a,now+ms,other,state.law(other).median(),Motion(m,a,now+ms,noise,ride.events));
        if(ride.displayTrain().run<0)p.next=-1;
        return p;
    }
    // Project the same conditional timing cells used by at(). The caller
    // combines alternative physical routes for the same public service.
    template<class Next> void events(const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,
                                     uint32_t now,Next next){
        if(!at(tt,ride,live,now).point.ok || winner>=n)return;
        auto a=measuredAnchor(tt,ride,live,now);auto& m=modes[winner];auto q=tt.plan(m.key);
        PhasePosterior base;auto& state=conditional(ride,m,a,base);Motion move(m,a,now,noise,ride.events);
        for(unsigned alt=0;alt<2;++alt){
            auto& law=state.law(alt);float w=state.probability(alt);
            for(int i=0;w>0 && i<MotionLaw::Cells;++i){
                float mass=w*law.mass(i);if(!(mass>0))continue;
                auto row=next(mass);if(!row)return;
                std::fill_n(row,q.n,CallTimes{});
                trajectory(q,m,hint,a,now,alt,.5f*(MotionLaw::z(i)+MotionLaw::z(i+1)),move,row);
            }
        }
    }
    RailQuery query(const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,uint32_t now){
        auto e=at(tt,ride,live,now);
        return {e,current(tt,ride,measuredAnchor(tt,ride,live,now),now)};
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
                auto& m=modes[j];m=prior(key,tt.plan(key),ride,a,noise,tt.tag);m.platforms=tt.tracks;
                float diff=ref.run>=0 || partial?0:float(ride.ranked(key,c.rank[j]))-float(bestRank);
                m.weight=expf(-diff/600.f);
            }
        }
        if(!n)return {};
        if(cached && checked==now)return envelope;
        checked=now;cached=true;envelope={};posterior.clear();posterior.partial=partial;
        speeds.disruption=noise.disruption.predict(now);
        speeds.interruption=speeds.disruption && a.fix.utc?noise.disruption.interruption((now-a.at)*.001f):0;
        speeds.slowTail=0;
        if(a.fix.utc && noise.disruption.episodes.enabled()){
            auto& d=noise.disruption;
            float age=(now-a.at)*.001f;
            speeds.slowTail=d.predict(a.at);
            speeds.dependence=d.memoryS>0?expf(-age/d.memoryS)*-expm1f(-age/d.episodes.onsetS):0;
            speeds.interruption=0;
        }
        float best=-1,clock=0,v1=0,v2=0,stopped=0;
        uint32_t heldStation=0;
        for(unsigned j=0;j<n;++j){
            auto& m=modes[j];auto q=tt.plan(m.key);Motion move(m,a,now,noise,ride.events);
            PhasePosterior base;auto& state=conditional(ride,m,a,base);
            for(unsigned alt=0;alt<2;++alt){
                float weight=m.weight*state.probability(alt);if(!(weight>0))continue;
                auto& law=state.law(alt);
                auto path=[&](float z){return trajectory(q,m,hint,a,now,alt,z,move);};
                float middle=law.median();
                auto f=path(middle);
                if(!f.ok){posterior.partial=true;continue;}
                bool preferred=display.run>=0?sameRun(display,m.key) && (alt==unsigned(state.preferOther())):weight>best;
                if(preferred){
                    best=weight;winner=j;envelope.point=f;envelope.departure=m.departure;
                    if(m.departure.call>=0)envelope.departure.waiting=state.probability(!m.departure.held());
                    envelope.reports=state.reports;envelope.views=state.views;
                    envelope.shift=0;
                    envelope.measuredLag=m.lag.at?m.lag.seconds:NAN;
                    envelope.pastEnd=f.next==int(q.n)-1 && f.platform && f.atStation==q.stop(q.n-1).id &&
                        !start && int64_t(a.fix.utc)+(now-a.at)/1000>q.arr(q.n-1)+f.delay+120;
                }
                float x[MotionLaw::Cells+1],previous=0,platformMass=0;
                float previousLag=0,lag1=0,lag2=0;
                bool running=noise.darwin && noise.darwin->weight>0;
                bool bounded=start || m.meets || move.dwell.enabled() || running || speeds.slowTail,extraHold=false;
                bool wasStopped=false,wasPlatform=false;uint32_t prevStation=0;
                for(int i=0;i<=MotionLaw::Cells;++i){
                    float z=MotionLaw::z(i);
                    auto sample=z==middle?f:path(z);
                    if(preferred && i==MotionLaw::Half && (state.reports || state.views))
                        envelope.shift=float(f.delay-sample.delay);
                    if(!sample.ok)sample=f;
                    x[i]=sample.chain;extraHold|=sample.extraHold;
                    // Ordered support, including flat stretches at stations.
                    if(i && (x[i]-x[i-1])*f.dir<0)x[i]=x[i-1];
                    float v=sample.speed,lag=sample.delay-f.delay;
                    if(f.blend && sample.blend)v=std::max(0.f,f.speed+move.correlated*(z-middle));
                    if(i){
                        float w=weight*law.mass(i-1);
                        if(bounded){
                            lag1+=law.mass(i-1)*(previousLag+lag)*.5f;
                            lag2+=law.mass(i-1)*(previousLag*previousLag+previousLag*lag+lag*lag)/3;
                        }
                        if(wasPlatform && sample.platform && prevStation==sample.atStation){
                            platformMass+=law.mass(i-1);
                            if(a.fix.utc && x[i]==a.measured())heldStation=sample.atStation;
                        }
                        if(n==1)speeds.put(alt,i-1,previous,v,sample.blend?move.independent:0);
                        v1+=w*(previous+v)/2;
                        v2+=w*((previous*previous+previous*v+v*v)/3+(sample.blend?move.independent:0));
                        stopped+=w*.5f*(int(wasStopped)+int(v<.5f));
                    }
                    previous=v;previousLag=lag;wasStopped=v<.5f;wasPlatform=sample.platform;prevStation=sample.atStation;
                }
                posterior.project(m.key,x,law,weight,f.dir,f.platform,alt,platformMass);
                float spread=start?0:m.spread(a,now-a.at);
                if(start || extraHold || running)spread=std::max(spread,sqrtf(std::max(0.f,lag2-lag1*lag1)));
                clock+=weight*spread;
            }
        }
        if(best<0 || !posterior.total){envelope={};return envelope;}
        auto& f=envelope.point;
        envelope.scheduleOnly=start;
        f.chain=posterior.median();
        if(display.run<0)f.next=-1;
        envelope.positionSpread=posterior.spread(f.chain);
        envelope.nearby=posterior.nearby(f.chain);
        posterior.tracks=tt.tracks;posterior.crossFix=a.crossFix;
        // A measured stand keeps its along-track coordinate. Attach
        // the cross-section for this call, never a nearby passing stop.
        if(heldStation && !tt.tracks.at(a.measured()).count()){
            for(unsigned i=0;i<tt.stations;++i)if(tt.anchors[i].id==heldStation){
                posterior.measuredStop=tt.tracks.at(tt.anchors[i].chain).along(a.measured());
                break;
            }
        }
        // A timetable identifies the stop. A single chosen service
        // can still have multiple possible physical platform tracks.
        if(f.platform)envelope.trackProbability=0;
        if(posterior.atom(f.chain)>0){
            auto platforms=posterior.platforms(f.chain);
            if((envelope.trackCount=platforms.tracks.count())){
                auto k=platforms.median();
                envelope.platformPoint=platforms.tracks.point(k);
                envelope.trackProbability=platforms.probability(k);
            }
        }
        if(float p=speeds.disruption*speeds.interruption){
            v1*=1-p;v2*=1-p;stopped+=p*(posterior.total-stopped);
        }
        envelope.clockSpread=clock/posterior.total;
        envelope.speedSpread=sqrtf(std::max(0.f,(v2-2*f.speed*v1)/posterior.total+f.speed*f.speed));
        if(!posterior.partial && !envelope.pastEnd)envelope.meanSpeed=v1/posterior.total;
        float hold=stopped/posterior.total;
        envelope.speedKnown=!posterior.partial && !envelope.pastEnd && (hold<.15f || hold>.85f) &&
            envelope.speedSpread<=std::max(6.f,.30f*f.speed);
        return envelope;
    }
};
}
