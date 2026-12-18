// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_display.h"
#include "ride_fix.h"

namespace badge::card {
// While the rider explicitly leaves rail, the state is a point in the map
// plane. A walk, bus ride or ferry can take any direction. Use the same
// posterior and station marginal as the rail display's pedestrian branch.
struct Connection {
    struct Noise {
        float motionMps=2,velocitySeconds=8,sharedMetres=6;
    } noise;
    RideReading latest{};
    bool active=false,located=false;
    uint32_t boundary=0;
    uint64_t completed=0;
    field::V centre{},velocity{};
    float variance=0;
    uint64_t elapsed(uint32_t now)const{return completed+(active?uint32_t(now-boundary):0);}
    void toggle(uint32_t now){
        if(active)completed+=uint32_t(now-boundary);
        active=!active;boundary=now;
        if(active && located){centre=latest.raw;variance=latest.sigma*latest.sigma;velocity={};}
    }
    float growth(float seconds)const{
        float speed=noise.motionMps+field::norm(velocity)*(1-expf(-seconds/noise.velocitySeconds));
        return speed*seconds;
    }
    field::V expected(float dt)const{
        return centre+velocity*(noise.velocitySeconds*(1-expf(-dt/noise.velocitySeconds)));
    }
    void observe(const RideReading& r){
        if(!std::isfinite(r.raw.x) || !std::isfinite(r.raw.y) || !(r.sigma>=0 && std::isfinite(r.sigma)))return;
        int32_t delta=located?int32_t(r.tick-latest.tick):0;
        if(!active){if(!located || delta>=0){latest=r;located=true;}return;}
        // A delayed sample from the train belongs to the preceding leg.
        if(int32_t(r.tick-boundary)<0)return;
        float dt=fabsf(float(delta))*.001f;
        float drift=growth(dt),obs=r.sigma*r.sigma;
        if(!located){centre=r.raw;variance=obs;}
        else{
            auto prior=delta>0?expected(dt):centre;
            if(delta>=0)variance+=drift*drift;
            else obs+=drift*drift;
            float gain=variance/(variance+obs+noise.sharedMetres*noise.sharedMetres);
            centre=prior+(r.raw-prior)*gain;
            variance*=1-gain;
        }
        if(!located || delta>=0){
            latest=r;located=true;
            velocity=std::isfinite(r.kmh) && r.kmh>0?r.course*(r.kmh/3.6f):field::V{};
        }
    }
    bool position(MapEstimate& e,ridebook::PositionDensity& d,uint32_t now)const{
        if(!active || !located)return false;
        float dt=std::max(0.f,int32_t(now-latest.tick)*.001f);
        e.station(d,expected(dt),hypotf(sqrtf(variance),noise.sharedMetres),growth(dt));
        e.source="between trains";return e.visible();
    }
};
}
