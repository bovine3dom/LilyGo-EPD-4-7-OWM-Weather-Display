// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include "nmea.h"
#include "../../../tools/ridebook/tunnel_forecast.hpp"
namespace badge {
// Keep receiver data and optional route projection together until the receiver epoch is complete.
struct RideReading {
    uint32_t tod,tick,utc; int line;
    float kmh,sigma; field::V raw; Location loc; bool aligned;field::V course{};
    int32_t latE5=0,lonE5=0;float coarse=0;
    float shift=0,velocity=NAN;ridebook::RailCovariance filter{};bool fromPhone=false;
    uint32_t request=0;
    field::MotionQuality uncertainty{};
    // Carry the single Kalman update for this receiver epoch across a gap.
    // The raw point still supplies the trip journal and timetable comparison.
    template<class Tracker> void filtered(const Tracker& t,const field::Pose& pose){
        if((!aligned && !coarse) || !loc.dir || pose.edge<0 || field::dot(pose.d,course)<.9f)return;
        ridebook::RailCovariance p;
        if(!t.covarianceAt(tick*.001f,p.xx,p.xv,p.vv))return;
        float offset=field::dot(pose.p-raw,pose.d);
        if(fabsf(offset)>std::max(20.f,3*sigma))return;
        shift=loc.dir*offset;velocity=pose.v;filter=p;
    }
    void record(const ridebook::Timetable& tt,ridebook::RideSession& trip,int active,
                const ridebook::StationPlaces* places)const{
        auto a=line==active?loc:Location{};
        trip.fix(tt,tick,utc,kmh,a.s,raw.x,raw.y,sigma,a.s>=0?a.dir:0,line==active && (aligned || coarse>0),places,coarse);
    }
};
// Take the stored epoch (including its inferred calendar date), independent of UART drain order.
inline void anchorRide(ridebook::TunnelAnchor& anchor,const RideReading& r,const ridebook::Timetable& tt,
                       const ridebook::RideSession& trip,int active,const ridebook::StationPlaces* places,float filtered=NAN){
    if(r.line!=active)return;
    const auto& p=trip.position;
    if(anchor.fix.utc && r.utc && std::abs(int64_t(r.utc)-anchor.fix.utc-int64_t((r.tick-anchor.at)/1000))>5)anchor={};
    if(!p.utc || p.utc!=r.utc || trip.lastAt!=r.tick){
        if(r.utc && r.aligned && r.loc.s>=0 && !std::isfinite(r.kmh)){
            // GGA is a measured position. Missing Doppler speed is not an observed stop.
            anchor={{r.utc,r.loc.s,r.loc.dir,0},r.tick,0,0,NAN,r.sigma};
        }
        // A rejected fix supplies no replacement for the last measured state.
        // Keep its tick, velocity and covariance until a new rail observation.
        return;
    }
    ridebook::Visit open;auto stop=trip.meter.current_stop(open)?trip.tableAnchor(tt,open.station,places):nullptr;
    bool speed=std::isfinite(r.kmh);
    if(speed || (stop && p.stationOnly==stop->id)){
        float v=speed && r.kmh>=1.8f?(std::isfinite(filtered) && filtered>=0?filtered:r.kmh/3.6f):0.f;
        anchor={p,r.tick,stop?stop->id:0u,stop?uint32_t(open.observed_ms()/1000):0u,v,std::max(r.sigma,p.spread),ridebook::paceOrigin(trip.trail,p)};
        if(r.filter.xx>0 && !stop && speed && r.kmh>=1.8f){
            anchor.fix.chain=std::max(0.f,p.chain+r.shift);anchor.mps=r.velocity;
            anchor.sigma=std::max(r.coarse,sqrtf(r.filter.xx));
            anchor.cross=r.filter.xv;anchor.speedVar=r.filter.vv;
        }
    }
}
// Condition the measurement on the chosen service. The network estimate
// and the raw observation in the trip journal remain independent of the pin.
inline void serviceAnchor(ridebook::TunnelAnchor& anchor,const ridebook::TunnelAnchor& prior,
                          const RideReading& r,const ridebook::RunPlan& run,Location on){
    if(!r.utc || !run.active(r.utc) || r.sigma<0 || !std::isfinite(r.sigma))return;
    const bool current=anchor.fix.utc==r.utc && anchor.at==r.tick;
    const bool aligned=on.s>=0 && (r.kmh<=7.2f || !std::isfinite(r.kmh) || on.dir);
    if(current && ridebook::onRun(run,anchor) &&
       (anchor.station || (aligned && std::fabs(on.s-r.loc.s)<1)))return;
    if(current)anchor=ridebook::onRun(run,prior)?prior:ridebook::TunnelAnchor{};
    if(!aligned || !(on.lateral2>=0 && std::isfinite(on.lateral2)))return;
    float sigma=hypotf(r.sigma,sqrtf(on.lateral2));
    float v=r.kmh/3.6f;
    ridebook::TunnelAnchor sample{{r.utc,on.s,on.dir,0,sigma,v},r.tick,0,0,v,sigma};
    if(ridebook::onRun(run,sample))anchor=sample;
}
inline Location pilotLocation(const Book& map,const NavFix& r,field::V raw,field::V unit){
    float strip=std::clamp(3*r.sigma,45.f,100.f);
    return map.locate({raw,unit,r.speed,-1,field::Free},0,!r.hasSpeed || r.speed<=2?260.f:strip);
}
inline RideReading rideReading(const NavFix& r,uint32_t tick,field::V raw,Location loc,int line){
    float strip=std::clamp(3*r.sigma,45.f,100.f);
    bool aligned=loc.lateral2<=strip*strip && (r.speed<=2 || (r.hasCourse && loc.dir!=0));
    // An unreported precision can support navigation; it cannot establish a stationary position cluster.
    float sigma=!r.hasSpeed && !r.hasPrecision?std::max(r.sigma,35.f):r.sigma;
    RideReading reading{r.utc,tick,r.unixSeconds,line,r.hasSpeed?r.speed*3.6f:NAN,sigma,raw,loc,aligned,{},
            int32_t(std::lround(r.lat*1e5)),int32_t(std::lround(r.lon*1e5))};
    reading.uncertainty=r.uncertainty;
    return reading;
}
// The marker can use GGA as soon as it arrives. The recorder waits briefly for the Doppler
// speed/date from RMC. Measure a receiver epoch once, even across separate UART drains.
class RideEpochs {
    RideReading pending{};uint32_t lastTod=0,lastTick=0,dateUtc=0,dateTod=0,dateTick=0;
    bool waiting=false,emitted=false;
    template<class F> void send(RideReading r,F emit){
        waiting=false;emitted=true;lastTod=r.tod;lastTick=r.tick;
        if(r.utc){dateUtc=r.utc;dateTod=r.tod;dateTick=r.tick;}
        else if(dateUtc){
            // GGA supplies the time of this actual fix. Carry only the calendar date, including midnight.
            uint32_t dt=r.tick-dateTick,step=(86400000u+r.tod-dateTod)%86400000u;
            if(dt<=600000 && std::abs(int64_t(dt)-step)<=2000)
                r.utc=dateUtc+(dateTod%1000+step)/1000;
        }
        emit(r);
    }
public:
    template<class F> void push(RideReading r,F emit){
        if(waiting && (pending.tod!=r.tod || r.tick-pending.tick>15000))send(pending,emit);
        if(emitted && r.tod==lastTod && r.tick-lastTick<=15000)return;
        if(waiting && pending.tod==r.tod){r.tick=pending.tick;if(!r.utc)r.utc=pending.utc;}
        if(std::isfinite(r.kmh))send(r,emit);
        else{waiting=true;pending=r;}
    }
    template<class F> void drain(uint32_t now,F emit){
        if(waiting && int32_t(now-pending.tick)>=1200)send(pending,emit);
    }
    template<class F> void finish(F emit){if(waiting)send(pending,emit);}
    uint32_t observedThrough(uint32_t now)const{return waiting?pending.tick:now;}
};
// Pilot replay with a measured speed and the corridor's own anchor table.
inline void recordFix(const Book& map,const ridebook::Timetable& tt,ridebook::RideSession& trip,
                      const NavFix& r,uint32_t tick,field::V raw,field::V unit){
    if(r.hasSpeed)rideReading(r,tick,raw,pilotLocation(map,r,raw,unit),-1).record(tt,trip,-1,nullptr);
}
}
