// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_display.h"
#include "connection_cloud.h"
#include "ride_fix.h"

namespace badge::card {
// Conditional on travel away from the mapped railway. Keep this law
// warm during automatic matching. Between trains gives it all the mass.
struct Connection {
    struct Noise {
        float motionMps=.52f,velocitySeconds=24,sharedMetres=6,providerTail=4;
        float turning=.32f,wander=1.6f,unknownMps=2;
    } noise;
    // Only receiver records can seed the measured graph on resumption.
    RideReading latest{};
    bool active=false,located=false,haveReading=false,speedKnown=false;
    uint32_t boundary=0,epoch=0;
    uint64_t completed=0;
    field::V centre{},velocity{};
    float variance=0;
    uint64_t elapsed(uint32_t now)const{return completed+(active?uint32_t(now-boundary):0);}
    void toggle(uint32_t now){
        if(active)completed+=uint32_t(now-boundary);
        active=!active;boundary=now;
        // A mode change imposes identity, not a new receiver observation.
        // Keep the fused centre (including provider and range evidence).
        if(active){velocity={};speedKnown=false;}
    }
    float growth(float seconds)const{
        float speed=speedKnown?noise.motionMps+noise.turning*field::norm(velocity)*
            (1-expf(-seconds/noise.velocitySeconds)):noise.unknownMps;
        return hypotf(noise.wander*sqrtf(seconds),speed*seconds);
    }
    field::V expected(float dt)const{
        return centre+velocity*(noise.velocitySeconds*(1-expf(-dt/noise.velocitySeconds)));
    }
    void observe(const RideReading& r,bool provider=false){
        if(!std::isfinite(r.raw.x) || !std::isfinite(r.raw.y) || !(r.sigma>=0 && std::isfinite(r.sigma)))return;
        // A delayed sample from the train belongs to the preceding leg.
        if(active && int32_t(r.tick-boundary)<0)return;
        if(!provider && (!haveReading || int32_t(r.tick-latest.tick)>=0)){latest=r;haveReading=true;}
        int32_t delta=located?int32_t(r.tick-epoch):0;
        float dt=fabsf(float(delta))*.001f;
        float drift=growth(dt),obs=r.sigma*r.sigma;
        if(!located){centre=r.raw;variance=obs;}
        else{
            auto prior=delta>0?expected(dt):centre;
            if(delta>=0)variance+=drift*drift;
            else obs+=drift*drift;
            auto error=r.raw-prior;
            float total=variance+obs+noise.sharedMetres*noise.sharedMetres;
            float gain=variance/total;
            // A moved access point can give a confident but distant result.
            // Retain a mixture of the prior and the ordinary update, including
            // the extra variance when the two disagree.
            float square=field::dot(error,error);
            float trust=provider?1/(1+square/(noise.providerTail*total)):1;
            centre=prior+error*(trust*gain);
            variance=variance*(1-trust*gain)+.5f*trust*(1-trust)*gain*gain*square;
        }
        if(!located || delta>=0){
            if(provider)velocity=velocity*expf(-dt/noise.velocitySeconds);
            else{
                speedKnown=std::isfinite(r.kmh) && r.kmh>=0;
                velocity=speedKnown?r.course*(r.kmh/3.6f):field::V{};
            }
            epoch=r.tick;located=true;
        }
    }
    // Project the same plane law used by the recorder. A code pair can
    // change the centre but leaves a free transverse direction. Keep the
    // wider eigenvalue when reducing the result to one isotropic variance.
    // Keep motion growth tied to the last observed position, even during
    // a sequence of one-second range updates.
    template<class Vote> bool condition(uint32_t at,unsigned signals,Vote vote){
        if(!located || (active && int32_t(at-boundary)<0))return false;
        int32_t delta=int32_t(at-epoch);
        float dt=fabsf(float(delta))*.001f,drift=growth(dt);
        auto prior=delta>=0?expected(dt):centre-(expected(dt)-centre);
        float base=variance+noise.sharedMetres*noise.sharedMetres;
        float projected=base+drift*drift;
        double mass=0,x=0,y=0,xx=0,xy=0,yy=0;
        if(!connectionCloud(sqrtf(projected),[&](float a,float b,float w){
            double p=w*vote(prior+field::V{a,b});
            if(!(p>=0 && std::isfinite(p)))return false;
            mass+=p;x+=p*a;y+=p*b;xx+=p*a*a;xy+=p*a*b;yy+=p*b*b;
            return true;
        }) || !(mass>0))return false;
        x/=mass;y/=mass;xx=xx/mass-x*x;xy=xy/mass-x*y;yy=yy/mass-y*y;
        double wide=.5*(xx+yy+hypot(xx-yy,2*xy));
        if(signals==2)wide=std::max(wide,double(projected));
        float gain=delta<0?base/projected:1.f;
        centre=centre+field::V{float(gain*x),float(gain*y)};
        variance=std::max(0.f,float(variance+gain*gain*(wide-projected)));
        return true;
    }
    bool position(MapEstimate& e,ridebook::PositionDensity& d,uint32_t now,float area=1,float rail=0)const{
        if(!located){if(active)e={};return e.visible();}
        float dt=std::max(0.f,int32_t(now-epoch)*.001f);
        float sigma=hypotf(sqrtf(variance),noise.sharedMetres);
        if(!active && e.visible())e.includeArea(d,expected(dt),hypotf(sigma,growth(dt)),area,rail);
        else{
            e={};e.station(d,expected(dt),sigma,growth(dt));
            e.source=active?"between trains":"unassigned";
        }
        return e.visible();
    }
};
}
