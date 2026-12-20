// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_display.h"
#include "connection_cloud.h"
#include "ride_fix.h"
#include "../../../tools/ridebook/rail_evidence.hpp"

namespace badge::card {
// Conditional on travel away from the mapped railway. Keep this law
// warm during automatic matching. Between trains gives it all the mass.
struct Connection {
    struct Noise {
        float motionMps=.4f,velocitySeconds=40,sharedMetres=6,providerTail=4;
        float turning=.32f,wander=1.6f,unknownMps=2;
        float badgeBiasM=35,biasS=180,movingS=10,settleS=60;
        float velocityS=10,changeMps=3,precisionM=15;
        ridebook::StandNoise stand{.08f,240,6,6,.6f,15,2};
    } noise;
    // Joint moments for physical location X and a persistent badge error B.
    // Badge GPS sees X+B. Phone, network and code observations see X.
    // Keep the negative covariance: repeated readings locate X+B much
    // more precisely than X, even when the reported accuracy is small.
    ridebook::StandFilter still;
    field::V bias{},courseMean{};
    float biasVariance=0,cross=0,precision=0;
    uint32_t courseAt=0;
    float stationary(uint32_t now)const{
        if(!still.last)return 0;
        float gap=float(int32_t(now/1000+1-still.last));
        float settled=noise.settleS>0?still.seconds/(still.seconds+noise.settleS):1.f;
        return still.probability*settled*expf(-std::max(0.f,gap)/noise.stand.persistence);
    }
    void boundMoments(){
        variance=std::max(0.f,variance);biasVariance=std::max(0.f,biasVariance);
        float limit=sqrtf(variance*biasVariance);
        cross=std::clamp(cross,-limit,limit);
    }
    // Only receiver records can seed the measured graph on resumption.
    RideReading latest{};
    bool active=false,located=false,haveReading=false,speedKnown=false;
    uint32_t boundary=0,epoch=0;
    uint64_t completed=0;
    field::V centre{},velocity{};
    float variance=0,velocityError=0;
    uint64_t elapsed(uint32_t now)const{return completed+(active?uint32_t(now-boundary):0);}
    void toggle(uint32_t now){
        if(active)completed+=uint32_t(now-boundary);
        active=!active;boundary=now;
        // A mode change imposes identity, not a new receiver observation.
        // Keep the fused centre (including provider and range evidence).
        if(active){velocity={};velocityError=0;speedKnown=false;}
    }
    float growth(float seconds)const{
        float speed=speedKnown?noise.motionMps+noise.turning*field::norm(velocity)*
            (1-expf(-seconds/noise.velocitySeconds)):noise.unknownMps;
        // Marginalise a stand which can end during the gap. A long
        // silence restores the full travel uncertainty.
        float same=stationary(epoch)*expf(-seconds/noise.stand.persistence);
        float ordinary=hypotf(noise.wander*sqrtf(seconds),speed*seconds*sqrtf(std::max(0.f,1-same)));
        return velocityError>0?hypotf(ordinary,velocityError*noise.velocitySeconds*
                                     -expm1f(-seconds/noise.velocitySeconds)):ordinary;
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
        bool onboard=!provider && !r.fromPhone;
        bool measured=!provider && r.kmh>=0 && std::isfinite(r.kmh);
        if(delta>=0 && measured){
            // A consistent walking velocity survives this average. An
            // abrupt change or a long gap favours the new Doppler sample.
            auto v=r.course*(r.kmh/3.6f);
            auto change=courseMean-v;
            float memory=courseAt && noise.velocityS>0?
                expf(-float(uint32_t(r.tick-courseAt))*.001f/noise.velocityS):0;
            float u=noise.changeMps*noise.changeMps;
            courseMean=v+change*(u>0?memory*u/(u+field::dot(change,change)):0);
            courseAt=r.tick;
            float speed=field::dot(r.course,r.course)>0?field::norm(courseMean):r.kmh/3.6f;
            still.observe(r.tick/1000+1,speed,r.raw.x,r.raw.y,r.sigma,noise.stand,r.uncertainty);
        }
        if(onboard && delta>=0)precision=r.sigma;
        float rest=stationary(delta>=0?r.tick:epoch);
        float memory=noise.movingS+(noise.biasS-noise.movingS)*rest;
        float retain=expf(-dt/memory);
        // Poor reception increases the part of the badge error that
        // persists across fixes. A provider radius belongs to that
        // provider alone and cannot change this scale.
        float sky=noise.precisionM>0?precision/hypotf(precision,noise.precisionM):1;
        float scale=noise.badgeBiasM*noise.badgeBiasM*rest*sky*sky;
        if(!located){
            biasVariance=scale;cross=onboard?-scale:0;
            centre=r.raw;variance=obs-cross;
        }else{
            auto prior=delta>0?expected(dt):centre;
            float h=onboard?1.f:0.f;
            if(delta>=0){
                variance+=drift*drift;
                bias=bias*retain;cross*=retain;
                biasVariance=retain*retain*biasVariance+(1-retain*retain)*scale;
            }else{
                // Regress the earlier receiver error on the current one.
                // Keep both clocks at the latest observation.
                h*=retain;obs+=drift*drift+(onboard?(1-retain*retain)*scale:0);
            }
            auto error=r.raw-prior-bias*h;
            float dx=variance+h*cross,db=cross+h*biasVariance;
            float total=std::max(0.f,dx+h*db)+obs+noise.sharedMetres*noise.sharedMetres;
            float gain=dx/total;
            // A moved access point can give a confident but distant result.
            // Retain a mixture of the prior and the ordinary update, including
            // the extra variance when the two disagree.
            float square=field::dot(error,error);
            float trust=provider?1/(1+square/(noise.providerTail*total)):1;
            centre=prior+error*(trust*gain);
            bias=bias+error*(trust*db/total);
            float reduce=trust*(1-.5f*(1-trust)*square/total)/total;
            variance-=reduce*dx*dx;biasVariance-=reduce*db*db;cross-=reduce*dx*db;
            boundMoments();
        }
        if(!located || delta>=0){
            if(provider){
                float fade=expf(-dt/noise.velocitySeconds);
                velocity=velocity*fade;velocityError*=fade;
            }else{
                speedKnown=measured;
                auto& motion=noise.stand.motion;
                float heading=motion.alignment(r.uncertainty);
                velocity=measured?courseMean*((1-rest)*heading):field::V{};
                // Marginalise direction and speed. Keep the missing
                // squared velocity of the mean vector in the spread.
                velocityError=measured && r.uncertainty.present()?(1-rest)*sqrtf(
                    motion.variance(0,r.uncertainty)+field::dot(courseMean,courseMean)*(1-heading*heading)):0;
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
        auto shift=field::V{float(gain*x),float(gain*y)};
        float slope=base>0?cross/base:0;
        float change=float(gain*gain*(wide-projected));
        centre=centre+shift;bias=bias+shift*slope;
        variance+=change;cross+=change*slope;biasVariance+=change*slope*slope;
        boundMoments();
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
