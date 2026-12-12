// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_belief.hpp"
#include "leg_speed.hpp"
#include "rail_kinematics.hpp"
namespace ridebook {
// Only receiver measurements create anchors. Forecasts are for the display.
struct TunnelAnchor {Position fix{};uint32_t at=0,station=0,observed=0;float mps=NAN,sigma=12;Position paceFrom{};
    float cross=0,speedVar=1;
    RailCovariance covariance(float cruiseSigma)const{
        return {sigma*sigma,cross,std::isfinite(mps)?speedVar:std::max(speedVar,cruiseSigma*cruiseSigma)};
    }
    RailWindow reachable(uint32_t now,int dir,bool waiting)const{
        if(!fix.utc)return {};
        return RailWindow::reachable(fix.chain,dir,(now-at)*.001f,waiting?0.f:mps,
                                     std::max(sigma,1.f),sqrtf(speedVar));
    }
};
// Keep a real earlier position from the same uninterrupted run of fixes. Gaps, duplicates and
// station clusters supply no running pace. Snapshot it before the recorder goes idle.
inline Position paceOrigin(const Trail& trail,Position p){
    if(p.stationOnly || !p.dir || !trail.first.utc || trail.last.utc!=p.utc)return {};
    Position best;auto offer=[&](Position x){if(x.utc>=trail.first.utc && x.dir==p.dir && !x.stationOnly &&
        x.utc<=p.utc && p.utc-x.utc>=15 && p.utc-x.utc<=120 && (!best.utc || x.utc<best.utc))best=x;};
    offer(trail.first);for(unsigned j=0;j<trail.n;++j)offer(trail.points[j]);return best;
}
inline float legPace(const RunPlan& q,const TunnelAnchor& a){
    auto old=a.paceFrom;auto p=a.fix;if(!old.utc || !p.dir || old.dir!=p.dir || old.utc>=p.utc ||
        p.utc-old.utc<15 || p.utc-old.utc>120 || a.station || p.stationOnly)return NAN;
    float distance=(p.chain-old.chain)*p.dir,pace=distance/float(p.utc-old.utc);
    if(distance<std::max(40.f,3*a.sigma) || pace>130)return NAN;
    for(unsigned i=1;i<q.n;++i){auto from=q.stop(i-1).chain,to=q.stop(i).chain;
        if((old.chain-from)*p.dir>=0 && (to-p.chain)*p.dir>=0 && !((q.flags(i-1)|q.flags(i))&1))return pace;}
    return NAN;
}
struct Forecast {bool ok=false,platform=false;float chain=0,speed=0;int dir=0,next=-1,delay=0;uint32_t atStation=0;float scheduleMps=0;bool blend=false;float gpsWeight=0,paceWeight=0;};
inline int dwell(const RunPlan& q,unsigned i){
    if(i+1==q.n || q.flags(i)&2)return 0;
    int printed=int(q.dep(i)-q.arr(i));return printed?printed:(q.flags(i)&4)?0:60;
}
// An explicit start compares waiting at a call with running on its outbound leg.
inline Forecast forecastPhase(const RunPlan& q,const TunnelAnchor& a,uint32_t now,float lag,float pace,
                              int start,bool waiting,float offset=0,const StationHint* hint=nullptr,float rate=1){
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
        if(ms<q.dep(start)*1000-7200000 || ms>q.arr(end)*1000+3600000)return out;
        t=(ms-q.dep(start)*1000)*.001f;
    }else if(!a.fix.utc || !q.active(a.fix.utc) || !std::isfinite(s) || a.mps<0 ||
             (a.fix.dir && a.fix.dir!=dir) || dir*(s-q.stop(0).chain)<-85 || dir*(s-q.stop(end).chain)>85)return out;
    int i=start;bool platform=waiting;
    for(unsigned j=0;start<0 && j<q.n;++j){
        if(a.mps<1 && !(q.flags(j)&2) && (a.station==q.stop(j).id || (!a.station && fabsf(s-q.stop(j).chain)<=65))){
            i=j;platform=true;s=q.stop(j).chain;break;}
        if(dir*(s-q.stop(j).chain)>=0)i=j;
    }
    if(i<0 || (start<0 && a.mps<1 && !platform) || (a.fix.stationOnly && !platform))return out;
    if(offset && !platform && unsigned(i)<end){
        // Perturb the actual anchor on its leg. A tail that reaches a call
        // enters that call, including its dwell and departure constraint.
        float along=dir*(s-q.stop(i).chain)+offset;
        s=q.stop(i).chain+dir*std::clamp(along,0.f,dir*(q.stop(i+1).chain-q.stop(i).chain));
    }
    float used=0;
    bool firstLeg=true;
    auto arrival=[&](unsigned next,float eta){
        // Report the next passenger call. A timing point can end a leg without a dwell.
        while(next<end && (q.flags(next)&2)){eta+=float(q.arr(next+1)-q.dep(next));++next;}
        out.next=next;out.delay=int(lroundf(eta))-int(q.arr(next)-origin);
    };
    for(;unsigned(i)<q.n;++i){
        out={true,platform,s,0,dir,-1,0,platform?q.stop(i).id:0u};
        if(unsigned(i)==end){arrival(i,used);return out;}
        bool launch=platform;
        if(platform){
            float length=dwell(q,i),observed=firstLeg && a.station==q.stop(i).id?a.observed:0;
            float remaining=std::max(0.f,length-observed);
            // A fix during a stop gives a presence time. The arrival could be earlier.
            if(hint)remaining=firstLeg?0:float(q.dep(i)-q.arr(i));
            else if(firstLeg && !a.station && !a.observed && (waiting || (std::isfinite(lag) && q.dep(i)>q.arr(i)))){
                float expected=float(q.dep(i)-a.fix.utc)+(std::isfinite(lag)?lag:0);
                remaining=std::clamp(expected,0.f,length);
            }
            // All paths have the same wall clock. A fast run can arrive
            // earlier and wait longer. Only a measured exit can start the
            // already-departed alternative before a published departure.
            remaining=std::max(remaining,departureRule(q,i).remaining(origin,used));
            if(t<used+remaining){arrival(i+1,used+remaining+float(q.arr(i+1)-q.dep(i)));return out;}
            used+=remaining;platform=false;
        }
        float span=dir*(q.stop(i+1).chain-q.stop(i).chain),distance=dir*(q.stop(i+1).chain-s);
        auto runtime=q.arr(i+1)-q.dep(i);
        if(!(span>0) || runtime<=0 || ((q.flags(i)|q.flags(i+1))&1))return {};
        float mean=span/float(runtime);bool anchored=firstLeg && !launch;
        LegSpeed running(mean,a.mps,pace);float dur=(anchored?running.timeTo(distance):float(runtime))/rate;
        firstLeg=false;
        if(t<used+dur){
            float dt=t-used;auto p=anchored?running.at(dt*rate):fullLeg(distance,dur,dt,launch,!(q.flags(i+1)&2));
            if(anchored)p.mps*=rate;
            out.platform=false;out.atStation=0;out.chain=s+dir*std::clamp(p.metres,0.f,distance);
            out.speed=p.mps;out.scheduleMps=anchored?mean:p.mps;
            if(anchored){
                out.blend=true;
                if(std::isfinite(a.mps))out.gpsWeight=std::max(0.f,1-dt/LegSpeed::Fast);
                if(std::isfinite(pace))out.paceWeight=std::max(0.f,1-dt/LegSpeed::Slow-out.gpsWeight);
            }
            arrival(i+1,used+dur);return out;
        }
        used+=dur;s=q.stop(i+1).chain;platform=!(q.flags(i+1)&2);
    }
    return {};
}
inline Forecast forecast(const RunPlan& q,const TunnelAnchor& a,uint32_t now,float lag=NAN,float pace=NAN,
                         const RideSession* ride=nullptr){
    auto start=departureBelief(q,a.fix,a.mps,a.sigma,a.paceFrom,a.station,ride);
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
