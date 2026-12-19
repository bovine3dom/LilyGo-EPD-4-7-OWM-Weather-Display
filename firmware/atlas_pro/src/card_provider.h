// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_passage.h"
#include "provider_location.h"

namespace badge::card {
struct ProviderNoise {
    // Initial conservative settings. Network locations can share routers,
    // towers and upstream phone estimates across consecutive requests.
    float sharedM=35,scale=1.5f,power=.4f,memoryS=180;
    float sigma(float radius)const{return hypotf(sharedM,scale*ridebook::PositionNoise::android(radius));}
    float weight(float gap)const{return power*(memoryS>0?-expm1f(-gap/memoryS):1);}
};
class ProviderBank {
public:
    struct Sample {
        sd::ReceiverEpoch fix{};
        uint32_t token=0;
        float power=0;
        unsigned generation=UINT32_MAX;
        uint8_t used=0;
        float effectiveSigma()const{return fix.sigmaM/sqrtf(power);}
    };
    ProviderNoise noise;
private:
    static constexpr unsigned Slots=32;
    Sample history[Slots];
    unsigned head=0,count=0;
    Sample& entry(unsigned i){return history[(head+i)%Slots];}
public:
    void clear(){head=count=0;}
    bool available()const{return count>0;}
    const Sample* add(const ProviderLocation& p,uint32_t request=0){
        if(!p.valid())return nullptr;
        int64_t closest=INT64_MAX;
        for(unsigned i=0;i<count;++i){
            auto& prev=entry(i);
            int64_t delta=std::llabs(prev.fix.stamp()-p.utcMs);
            // Android can revise wall time between a current result and a
            // cache read. The elapsed token wraps every 49.7 days.
            if(!delta || (prev.token==p.sample && delta<INT32_MAX))return nullptr;
            closest=std::min(closest,delta);
        }
        if(count==Slots){head=(head+1)%Slots;--count;}
        auto& next=entry(count++);next={};next.token=p.sample;
        next.power=noise.weight(closest*.001f);
        next.fix={int32_t(lround(p.lat*.01)),int32_t(lround(p.lon*.01)),p.utcMs/1000,p.tick,NAN,
                  noise.sigma(p.radius),true,uint16_t(p.utcMs%1000),true};
        next.fix.request=request;
        return &next;
    }
    void condition(CardPassage& path){
        if(!path.ready())return;
        for(unsigned i=0;i<count;++i){
            auto& p=entry(i);
            if(p.generation!=path.generation()){p.generation=path.generation();p.used=0;}
            if(p.used!=(1u<<path.branches())-1)path.provider(p.fix,p.power,&p.used);
        }
    }
};
}
