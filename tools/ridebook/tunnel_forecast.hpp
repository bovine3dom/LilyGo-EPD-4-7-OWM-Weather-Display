// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_session.hpp"
#include "leg_speed.hpp"
#include "rail_kinematics.hpp"
#include "darwin_prior.hpp"
namespace ridebook {
// Only receiver measurements create anchors. Forecasts are for the display.
struct TunnelAnchor {Position fix{};uint32_t at=0,station=0,observed=0;float mps=NAN,sigma=12;Position paceFrom{};
    float cross=0,speedVar=1;CrossFix crossFix{};
    // Signed progress can start on mapped station track before a
    // service section. The timetable fix keeps its first call's chain.
    float lead=0,extent=0;
    float measured()const{return fix.chain-fix.dir*lead;}
    RailCovariance covariance(float cruiseSigma)const{
        return {sigma*sigma,cross,std::isfinite(mps)?speedVar:std::max(speedVar,cruiseSigma*cruiseSigma)};
    }
    RailWindow reachable(uint32_t now,int dir,bool waiting,float limit=INFINITY)const{
        if(!fix.utc)return {};
        return RailWindow::reachable(measured(),dir,(now-at)*.001f,waiting?0.f:std::min(mps,limit),
                                     std::max(sigma,1.f),sqrtf(speedVar));
    }
};
inline float legPace(const RunPlan& q,const TunnelAnchor& a){
    auto old=a.paceFrom;auto p=a.fix;if(!old.utc || !p.dir || old.dir!=p.dir || old.utc>=p.utc ||
        p.utc-old.utc<15 || p.utc-old.utc>120 || a.station || p.stationOnly)return NAN;
    float distance=(p.chain-old.chain)*p.dir,pace=distance/float(p.utc-old.utc);
    if(distance<std::max(40.f,3*a.sigma) || pace>130)return NAN;
    for(unsigned i=1;i<q.n;++i){auto from=q.stop(i-1).chain,to=q.stop(i).chain;
        if((old.chain-from)*p.dir>=0 && (to-p.chain)*p.dir>=0 && !((q.flags(i-1)|q.flags(i))&1))return pace;}
    return NAN;
}
struct Forecast {bool ok=false,platform=false;float chain=0,speed=0;int dir=0,next=-1,delay=0;uint32_t atStation=0;float scheduleMps=0;bool blend=false,extraHold=false;float gpsWeight=0,paceWeight=0;};
inline int dwell(const RunPlan& q,unsigned i){
    if(i+1==q.n || q.flags(i)&2)return 0;
    return int(q.dep(i)-q.arr(i));
}
// A section can start at a reversal. A fix on the incoming railway can be
// close to the outbound section yet have the opposite direction of travel.
inline bool onRun(const RunPlan& q,const TunnelAnchor& a){
    if(q.n<2 || !a.fix.utc || !q.active(a.fix.utc) || !std::isfinite(a.fix.chain) || a.mps<0)return false;
    float first=q.stop(0).chain,last=q.stop(q.n-1).chain;
    int dir=last>first?1:-1;
    return (!a.fix.dir || a.fix.dir==dir) && dir*(a.fix.chain-first)>=-85 && dir*(a.fix.chain-last)<=85;
}
// UTC events traversed by one sample from the motion distribution. Zero
// means the event precedes the anchor or falls outside the route window.
struct CallTimes {uint32_t arrival=0,departure=0;};
// An explicit start compares waiting at a call with running on its outbound leg.
inline Forecast forecastPhase(const RunPlan& q,const TunnelAnchor& a,uint32_t now,float lag,float pace,
                              int start,bool waiting,float offset=0,const StationHint* hint=nullptr,float rate=1,bool timedRelease=false,bool restart=false,MeetHold meet={},
                              int fitted=-1,const LegSpeed* prepared=nullptr,float target=NAN,TrafficPhase traffic={},SpeedMemory memory={},CallTimes* events=nullptr,RunProgress progress={}){
    Forecast out;
    if(q.n<2 || q.typical)return out;
    int dir=q.stop(q.n-1).chain>q.stop(0).chain?1:-1;float s=a.fix.chain;
    int64_t origin=a.fix.utc;float t=(now-a.at)/1000.f;
    unsigned end=q.n-1;
    if(hint){
        if(hint->board>=hint->end || hint->end>=q.n)return out;
        start=hint->board;end=hint->end;waiting=true;s=q.stop(start).chain;
        origin=q.dep(start)+hint->lag;
        auto ms=hint->clock(now)-int64_t(hint->lag)*1000;
        if(hint->clock(now)<q.dep(start)*1000-7200000 || ms>q.arr(end)*1000+3600000)return out;
        t=(ms-q.dep(start)*1000)*.001f;
    }else{
        if(!onRun(q,a))return out;
        s=q.stop(0).chain+dir*std::clamp(dir*(s-q.stop(0).chain),0.f,dir*(q.stop(end).chain-q.stop(0).chain));
    }
    // For a call sheet, continue the same path to the end of the window.
    // Keep the rate, delays and observation age from the original query.
    if(events)t=INFINITY;
    int i=start;bool platform=waiting;
    for(unsigned j=0;start<0 && j<q.n;++j){
        if(a.mps<1 && !(q.flags(j)&2) && (a.station==q.stop(j).id || (!a.station && fabsf(s-q.stop(j).chain)<=65))){
            i=j;platform=true;s=q.stop(j).chain;break;}
        if(dir*(s-q.stop(j).chain)>=0)i=j;
    }
    if(i<0 || (start<0 && a.mps<1 && !platform) || (a.fix.stationOnly && !platform))return out;
    bool approach=!hint && i==0 && a.lead>0 && a.fix.chain==q.stop(0).chain;
    if(approach)s=a.measured();
    if(offset && !platform && unsigned(i)<end){
        // Perturb the actual anchor on its leg. A tail that reaches a call
        // enters that call, including its dwell and departure constraint.
        float along=dir*(s-q.stop(i).chain)+offset;
        s=q.stop(i).chain+dir*std::clamp(along,approach?-a.extent:0.f,dir*(q.stop(i+1).chain-q.stop(i).chain));
    }
    const float baseRate=rate;
    float used=0,through=NAN;
    bool firstLeg=true;
    auto arrival=[&](unsigned next,float eta,float speed=NAN){
        // Use the same speed through each timing point for the ETA and map.
        while(next<end && (q.flags(next)&2)){
            auto leg=q.profile(next,rate,speed);eta+=leg.duration;speed=leg.finish;++next;
        }
        out.next=next;out.delay=int(lroundf(eta))-int(q.arr(next)-origin);
        out.extraHold=meet.added>0;
    };
    for(;unsigned(i)<q.n;++i){
        out={true,platform,s,0,dir,-1,0,platform?q.stop(i).id:0u};
        if(unsigned(i)==end){arrival(i,used);return out;}
        bool launch=platform;
        if(platform){
            float length=dwell(q,i),observed=firstLeg && a.station==q.stop(i).id?a.observed:0;
            float remaining=std::max(0.f,length-observed);
            // A fix during a stop gives a presence time. The arrival could be earlier.
            if(firstLeg && timedRelease)remaining=std::max(0.f,float(q.dep(i)-origin)+lag);
            else if(hint)remaining=firstLeg?0:length;
            else if(firstLeg && !a.station && !a.observed && (waiting || (std::isfinite(lag) && q.dep(i)>q.arr(i)))){
                float expected=float(q.dep(i)-a.fix.utc)+(std::isfinite(lag)?lag:0);
                remaining=std::clamp(expected,0.f,length);
            }
            // All paths have the same wall clock. A fast run can arrive
            // earlier and wait longer. Only a measured exit can start the
            // already-departed alternative before a published departure.
            remaining=std::max(remaining,departureRule(q,i).remaining(origin,used));
            if(firstLeg)remaining=std::max(remaining,traffic.seconds);
            // A rider's boarding interval already supplies its release law.
            // Keep the remaining calls on this same sampled path.
            if(meet.dwell){
                if(departureRule(q,i).utc && !(firstLeg && (hint || meet.boarding)))
                    remaining=meet.release(i,length,remaining,firstLeg,observed,float(origin-q.arr(i)));
            }else if(!firstLeg && meet.exposure)
                remaining+=meet.extra(i,float(origin-q.dep(i))+used+remaining);
            used+=remaining;
            if(events)events[i].departure=uint32_t(origin+lroundf(used));
        }
        // One running clock per public leg, including its timing points.
        // Leave the observed speed and the rider's release interval intact.
        if(progress.prior && (firstLeg || !(q.flags(i)&2))){
            float delay=launch?float(origin-q.dep(i))+used:lag;
            rate=progress.rate(q,i,a.fix.utc,baseRate,delay,launch);
        }
        if(launch && t<used){arrival(i+1,used+q.profile(i,rate).duration);return out;}
        platform=false;
        float span=dir*(q.stop(i+1).chain-q.stop(i).chain),distance=dir*(q.stop(i+1).chain-s);
        auto runtime=q.arr(i+1)-q.dep(i);
        if(!(span>0) || runtime<=0 || ((q.flags(i)|q.flags(i+1))&1))return {};
        bool anchored=firstLeg && !launch;
        bool measured=anchored && (restart || std::isfinite(a.mps) || std::isfinite(pace));
        // The unperturbed profile of the measured leg is common to all
        // motion cells and frames until the anchor or the service changes.
        auto reference=measured && i==fitted && prepared?*prepared:q.profile(i,measured?1:rate,launch?NAN:through);
        auto leg=reference;
#if !defined(ARDUINO_ARCH_ESP32) || defined(H752_DARWIN_TRIAL)
        RunningRestriction incident;
        bool restricted=false;
        float incidentLoss=0;
#endif
        if(anchored){
            float v=restart?0:a.mps;
            if(traffic.seconds>0){
                // Spend the delay on this leg. Reserve room to brake before
                // the next call, even on a path with a long clearance time.
                v=std::min(v,std::min(q.ceiling(s),sqrtf(2*TrainRates::Brake*distance)));
                used=traffic.seconds;
                if(!traffic.brake && v>0)used=std::min(used,std::max(0.f,distance/v-v/(2*TrainRates::Brake)));
                auto release=traffic.at(v,used);
                if(t<used){
                    auto here=traffic.at(v,t);
                    out.chain=s+dir*here.metres;out.speed=here.mps;
                    out.scheduleMps=reference.passage(span-distance+here.metres).mps;
                }
                s+=dir*release.metres;distance=std::max(0.f,distance-release.metres);
                // Use the same cruise evidence on each side of the
                // free/slow boundary. A short wait must cost time.
                v=release.mps;
            }
            if(measured){
                // Scale the moving portion of this path, then fit the
                // braking curve. Time scaling after the fit would also
                // multiply the acceleration and braking rates by rate².
                float cruise=i==fitted && std::isfinite(target)?target:leg.goal;
                leg.goal=std::min(LegSpeed::Top,cruise*rate);
                leg.finish=q.passageSpeed(i+1,rate);
                if(!restart && !traffic.seconds && std::isfinite(v)){
                    float bound=4*sqrtf(a.speedVar);
                    v+=std::clamp(v*(baseRate-1),-bound,bound);
                }
            }
#if !defined(ARDUINO_ARCH_ESP32) || defined(H752_DARWIN_TRIAL)
            if(progress.prior && progress.prior->restrictionMps2>0 && measured && rate<baseRate){
                // Spend the SAME Darwin delay at a restriction instead of
                // applying it twice. Preserve the final speed into the call.
                auto clear=leg;
                float cruise=i==fitted && std::isfinite(target)?target:reference.goal;
                clear.goal=std::min(LegSpeed::Top,cruise*baseRate);
                clear=clear.remaining(distance,v,pace*baseRate,memory);
                leg=leg.remaining(distance,v,pace*baseRate,memory);
                float loss=leg.duration-clear.duration;
                float peak=std::max({clear.start,clear.knot,clear.goal,clear.finish});
                if(leg.finish==clear.finish && incident.fit(clear.duration,loss,peak,progress.prior->restrictionMps2,
                                                          MotionLaw::percentile(progress.z))){
                    leg=clear;restricted=true;incidentLoss=loss;
                }
            }else
#endif
            leg=leg.remaining(distance,v,pace*baseRate,memory);
        }else if(launch && distance!=span)
            leg=LegSpeed::scheduled(distance,float(runtime)/rate,0,leg.finish,
                                    q.limits?q.limits->direction(dir):nullptr,dir*s);
        float dur=leg.duration;
#if !defined(ARDUINO_ARCH_ESP32) || defined(H752_DARWIN_TRIAL)
        // A measured crawl already has a clearance law. The next
        // possible incident starts on the remaining running clock.
        if(!restricted && std::isfinite(progress.episode.onset)){
            auto peak=std::max({leg.start,leg.knot,leg.goal,leg.finish});
            incidentLoss=progress.episode.leg(dur,peak,incident);
            restricted=incidentLoss>0;
        }
        dur+=incidentLoss;
#endif
        firstLeg=false;
        if(t<used){arrival(i+1,used+dur,leg.finish);return out;}
        if(t<used+dur){
            float dt=t-used;
#if !defined(ARDUINO_ARCH_ESP32) || defined(H752_DARWIN_TRIAL)
            auto clock=restricted?incident.at(dt):RunningRestriction::Sample{dt,1};
            dt=clock.progress;auto p=leg.at(dt);p.mps*=clock.rate;
#else
            auto p=leg.at(dt);
#endif
            out.platform=false;out.atStation=0;out.chain=s+dir*std::clamp(p.metres,0.f,distance);
            out.speed=p.mps;out.scheduleMps=p.mps;
            if(anchored){
                if(measured)out.scheduleMps=reference.passage(span-distance+p.metres).mps;
                out.blend=dt<leg.brakeAt;
#if !defined(ARDUINO_ARCH_ESP32) || defined(H752_DARWIN_TRIAL)
                if(clock.rate<1 && progress.episode.brake>0)out.blend=false;
#endif
                if(out.blend && measured){
                    float raw=std::max(0.f,1-dt/leg.first);
                    if(std::isfinite(a.mps))out.gpsWeight=raw;
                    if(std::isfinite(pace))out.paceWeight=raw-out.gpsWeight+(1-raw)*(1-memory.speed/memory.pace)*
                        std::clamp(1-(dt-leg.first)/leg.second,0.f,1.f);
                }
            }
            arrival(i+1,used+dur,leg.finish);return out;
        }
        through=leg.finish;used+=dur;s=q.stop(i+1).chain;platform=!(q.flags(i+1)&2);
        if(events && platform)events[i+1].arrival=uint32_t(origin+lroundf(used));
    }
    return {};
}
inline Forecast forecast(const RunPlan& q,const TunnelAnchor& a,uint32_t now,float lag=NAN,float pace=NAN,
                         const RideSession* ride=nullptr){
    auto start=departureBelief(q,a.fix,a.mps,a.sigma,a.paceFrom,a.station,ride?&ride->events:nullptr);
    return forecastPhase(q,a,now,lag,pace,start.call,start.held());
}
inline Forecast scheduleCoast(const Timetable& tt,const RideSession& ride,const TunnelAnchor& a,uint32_t now){
    if(!a.fix.utc)return {};
    auto ref=ride.reference(); // A pin, a confirmed run, or a single survivor supported by movement.
    if(ref.run>=0)return forecast(tt.plan(ref),a,now,NAN,NAN,&ride);
    auto& set=ride.coast;
    if(set.n<2 || set.n!=ride.service.candidates || (!a.fix.dir && !a.station))return {};
    Forecast first;uint32_t next=0;float low=INFINITY,high=-INFINITY,slow=INFINITY,fast=0;
    for(unsigned j=0;j<set.n;++j){
        auto q=tt.plan(set.keys[j]);auto f=forecast(q,a,now,NAN,NAN,&ride);
        if(!f.ok || f.next<0)return {};
        auto call=q.stop(f.next).id;
        if(!j){first=f;next=call;}
        else if(f.dir!=first.dir || f.platform!=first.platform || f.atStation!=first.atStation ||
                (!f.platform && call!=next))return {};
        low=std::min(low,f.chain);high=std::max(high,f.chain);slow=std::min(slow,f.speed);fast=std::max(fast,f.speed);
        if(high-low>75 || fast-slow>2.5f)return {};
    }
    // A common location gives neither a train number nor a service-specific delay.
    first.chain=(low+high)*.5f;first.speed=(slow+fast)*.5f;first.next=-1;first.delay=0;return first;
}
}
