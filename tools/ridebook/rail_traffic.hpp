// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_kinematics.hpp"
#include "rail_evidence.hpp"
namespace ridebook {
// Doppler survives a poor lateral position. Keep a few separate epochs
// so an isolated low speed has less weight than a sustained crawl.
struct TrafficHistory {
    struct Sample {uint32_t utc;float mps,x,y;};
    static constexpr unsigned Count=12;
    Sample samples[Count]{};
    unsigned next=0;
    StandFilter pause;
    void observe(uint32_t utc,float v,float x,float y,float sigma=10,const StandNoise& tune={},
                 field::MotionQuality quality={}){
        pause.observe(utc,v,x,y,sigma,tune,quality);
        if(!utc || !(v>=0 && v<=TrainRates::Top))return;
        auto last=samples[(next+Count-1)%Count].utc;
        if(last && utc<=last+1)return;
        samples[next]={utc,v,x,y};next=(next+1)%Count;
    }
    // A low Doppler reading alone can look like a slow departure.
    // Compare the antenna positions over a continuous series of fixes.
    float standing(uint32_t utc,float v,float offset,float& span)const{
        auto a=samples[(next+Count-1)%Count];
        if(!a.utc || utc-a.utc>1 || !(v>=0 && v<4))return 0;
        float weight=0;
        for(unsigned j=1;j<Count;++j){
            auto b=samples[(next+Count-1-j)%Count];
            if(!b.utc || b.mps>4 || a.utc-b.utc>span+6)break;
            float dx=a.x-b.x,dy=a.y-b.y,d2=dx*dx+dy*dy;
            if(!(d2<30*30))break;
            span=a.utc-b.utc;
            weight+=1/(1+d2/225);
        }
        // Give sustained observations more weight than a short pause.
        float speed=v*v/6.25f;
        return std::min(1.f,weight/5)/(1+speed*speed+offset*offset/8100);
    }
    float support(uint32_t utc,float v)const{
        float weight=0;
        for(auto s:samples){
            if(!s.utc || s.utc>=utc || utc-s.utc>150)continue;
            float age=(utc-s.utc)/30.f,d=(s.mps-v)/4.f;
            weight+=1/((1+age*age)*(1+d*d));
        }
        // Correlated fixes saturate. A repaint contributes no evidence.
        return std::min(1.f,weight*.25f);
    }
};
// Estimate the duration of a stand from raw positions and speeds.
// Keep the start fixed so that a walk cannot drag the cluster along.
struct ObservedStand {
    uint32_t first=0,last=0;
    float x=0,y=0;
    void observe(uint32_t utc,float v,float east,float north,bool bridge=false){
        float dx=east-x,dy=north-y;
        if(!utc || utc-last>(bridge?180:6) || dx*dx+dy*dy>30*30)first=0;
        // Test an isolated spike as missing evidence until a slow
        // fix returns to the *same* cluster. Time alone adds no data.
        if(!(v>=0 && v<2)){if(!bridge)first=0;return;}
        if(!first){first=utc;x=east;y=north;}
        last=utc;
    }
    float duration(uint32_t utc)const{return first && utc==last?float(last-first):0;}
};
// A possible additional hold is already in progress. A latent
// exponential clearance rate with Gamma(2, 1 s) prior gives survival
// P(T>t+u | T>t) = ((1+t)/(1+t+u))^2. Draw the residual from the
// existing trajectory quantile. The modelling unit here is seconds.
inline float remainingHold(float elapsed,float z,float probability=1,float scale=1,float shape=2){
    if(!(elapsed>0 && probability>0))return 0;
    float p=std::max(.00001f,MotionLaw::percentile(z))/probability;
    if(p>=1)return 0;
    return scale*(1+elapsed)*((shape==2?1/sqrtf(p):powf(p,-1/shape))-1);
}
// Extra station time H has an atom at zero and a Lomax tail:
// P(H > t) = p (b/(b+t))^3, E[H] = p b/2. Delay and b use seconds.
struct DwellNoise {
    Response probability{0,0,1},scale{150,270,900};
    Response trafficOdds{.1f,1,1200};
    float future=1;
    bool enabled()const{return probability.near>0 || probability.far>0;}
    float wait(float rank,float late,float load,float length,float observed,bool present)const{
        float p=probability(late),b=scale(late);
        float odds=1+trafficOdds(late)*load;
        p=p*odds/(1+p*(odds-1));
        // Represent the infinite endpoint by the centre of the first cell.
        float u=std::max(rank,.5f*MotionLaw::normal(1));
        // Running and future dwell share a quantile. Discount the
        // extra time to allow for their imperfect correlation.
        if(!present)return u<p?future*b*(cbrtf(p/u)-1):0;
        // A sample during a stop selects in proportion to stop length.
        // Given presence over t seconds, residual survival at r is
        // E[(length+H-t-r)+] / E[(length+H-t)+]. Invert the two pieces.
        float left=std::max(0.f,length-observed),spent=std::max(0.f,observed-length);
        float mean=.5f*p*b,ratio=b/(b+spent);
        float target=u*(left+mean*ratio*ratio);
        if(target>=mean)return std::max(0.f,left+mean-target);
        return std::max(0.f,left+b*(sqrtf(mean/target)-1)-spent);
    }
};
// One sampled clearance budget per trajectory. Opposing timetable
// occupation describes potential contention, not another observation.
struct MeetHold {
    const uint8_t* exposure=nullptr;
    float quantile=.5f,added=0;
    const uint8_t* timing=nullptr;
    const DwellNoise* dwell=nullptr;
    float delay=0,stand=0;
    bool boarding=false;
    float traffic(unsigned call,float lag,float& peak)const{
        float hour=exposure[call]/255.f,load=hour;
        peak=hour;
        if(timing){
            // Mix the local slot with the broad prior. Other trains can
            // also run late. Return to the hourly mean after the last bin.
            auto knots=timing+7*call;
            auto at=[&](unsigned j){return float((knots[j/2]>>(4*(j%2)))&15)/15;};
            peak=.5f*(hour+std::max(hour,at(13)));
            float x=lag/300;
            if(x<13){
                unsigned i=unsigned(x);
                float left=at(i),right=i==12?hour:at(i+1);
                load=.5f*(hour+left+(right-left)*(x-i));
            }
        }
        return load;
    }
    float release(unsigned call,float length,float remaining,bool present,float observed,float sinceArrival){
        // Use one service clock across the bank. Adjacent slow paths
        // must stay ordered when they cross a sharp peak in the traffic.
        float peak=0,load=exposure?traffic(call,delay,peak):0;
        // Waiting for the public clock can explain an early stand.
        float span=std::clamp(std::max(stand,observed),0.f,std::max(0.f,sinceArrival));
        float wait=dwell->wait(quantile,delay,load,length,span,present);
        // A stop has one release time. The public minimum, observed
        // stand and possible conflict can cover the same interval.
        float extra=std::max(0.f,(present?wait:length+wait)-remaining-added);
        added+=extra;
        return remaining+extra;
    }
    float extra(unsigned call,float late){
        if(!exposure || late<=added)return 0;
        // Trial prior: equal chances of yielding in a conflict, a uniform
        // clearance up to three minutes, half the scale at +5 minutes.
        float lag=late-added,peak=0,load=traffic(call,lag,peak);
        // Use a common normaliser at every knot. A 300 s interval
        // can remove at most 180 s of hold, preserving time order.
        if(2*quantile>=load || peak<=0)return 0;
        float wait=180*(lag/(lag+300))*((load-2*quantile)/peak);
        // One opposing service can affect several successive blocks.
        // Another projected stop can increase the budget, not repeat it.
        float increment=std::max(0.f,wait-added);
        added+=increment;
        return increment;
    }
};
struct TrafficPhase {
    float seconds=0;
    bool brake=false;
    LegSpeed::Point at(float v,float t)const{
        float moving=brake?std::min(t,v/TrainRates::Brake):t;
        float end=brake?std::max(0.f,v-TrainRates::Brake*moving):v;
        return {.5f*(v+end)*moving,end};
    }
};
struct TrafficLaw {
    float slow=0,held=0,lifetime=0;
    void fit(const TrafficHistory& history,uint32_t utc,float v,float scheduled,float signal=0){
        // Engineering priors in SI units. Compare with the local profile,
        // including its launch, line limits and normal braking at the call.
        float deficit=std::clamp((scheduled-v)/std::max(3.f,.22f*scheduled),0.f,4.f);
        float evidence=history.support(utc,v);
        float odds=(1.4f+.75f*evidence)*deficit-3-v*v/20+4/(1+v*v);
        // A mapped main signal gives a possible stopping site. Its
        // aspect is unknown. A missing map entry leaves both odds intact.
        slow=1/(1+expf(-odds)/(1+.5f*signal));
        held=slow/(1+v*v/(6.25f*(1+signal)));
        lifetime=90+60*evidence;
    }
    TrafficPhase phase(float z)const{
        // Ordered paths: brake and wait, crawl, or run freely. The
        // probability of a continuing restriction is slow*exp(-t/lifetime).
        float p=MotionLaw::percentile(z);
        if(p>=slow || slow<=.00001f)return {};
        return {lifetime*logf(slow/std::max(.00001f,p)),p<held};
    }
};
}
