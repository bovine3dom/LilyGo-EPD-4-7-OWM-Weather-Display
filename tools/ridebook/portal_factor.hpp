// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_radio.hpp"

namespace ridebook {
// A likelihood on the existing trajectory. The map contains distances, and
// the receiver contains ticks. Only the caller knows how a train moves.
struct PortalFactor {
    struct Result {
        float evidence=1;
        TimingPeak main,other;
        float tail=0;
        unsigned fades=0;
    };
    static float alignment(const RailPortals& map,int line,const Forecast& a,const Forecast& b,bool complete,float& portal){
        if(!a.ok || !b.ok || a.platform || a.dir!=b.dir || (b.chain-a.chain)*a.dir<1)return 0;
        float mid=.5f*(a.chain+b.chain),best=0;
        auto consider=[&](RailPortals::Span s){
            if(s.kind!=RailPortals::Bore || map.at(line,s.lo-.1f).kind!=RailPortals::Open ||
               map.at(line,s.hi).kind!=RailPortals::Open)return;
            // Compare both ends with ONE bore. Partial darkness only requires the
            // exit to be ahead. Allow for the sampling interval and speed errors.
            float in=a.dir>0?s.lo:s.hi,out=a.dir>0?s.hi:s.lo;
            float dx=(a.chain-in)*a.dir/std::max(6.f,a.speed);
            float dy=(b.chain-out)*b.dir/std::max(6.f,b.speed);
            if(!complete)dy=std::max(0.f,dy);
            float width=10+std::min(16.f,.10f*(s.hi-s.lo)/std::max(6.f,a.speed));
            float z=(dx*dx+dy*dy)/(width*width);
            if(z<16){float value=expf(-.5f*z);if(value>best){best=value;portal=s.lo;}}
        };
        auto s=map.at(line,mid);
        if(s.kind==RailPortals::Open){consider(map.at(line,s.lo-.1f));consider(map.at(line,s.hi));}
        else consider(s);
        return best;
    }
    template<class Path>
    static Result fit(const RailRadio& rf,const RailPortals& map,uint32_t now,uint32_t age,float sigma,bool split,Path path){
        constexpr int Half=24,Step=5,N=Half*2+1;
        float mass[N],prior=0;
        for(int i=0;i<N;++i){
            float z=(i-Half)*Step/std::clamp(sigma,6.f,60.f);
            mass[i]=expf(-.5f*z*z);prior+=mass[i];
        }
        Result result;
        float last[N],weight[N]{};
        std::fill_n(last,N,-1.f);
        for(unsigned j=0;j<rf.count();++j){
            auto& e=rf.event(j);
            if(now-e.entry>age || now-e.exit>=600000)continue;
            // Zero signals make a stronger contrast than a loss of some channels.
            // A surface fade is possible in every bin. The 1 below keeps it viable.
            float odds=e.zero>=2?64.f:e.dark>=2?9.f:3.f;
            if(!e.complete)odds=sqrtf(odds);
            odds*=1-(now-e.exit)/600000.f;
            float increase=0;
            for(int i=0;i<N;++i){
                int32_t delay=(i-Half)*Step*1000;
                if(int64_t(now-e.entry)+delay>age)continue;
                float advance=std::max(0.f,-.001f*delay);
                auto a=path(e.entry-delay,advance),b=path(e.exit-delay,advance);
                float portal=-1;
                float gain=odds*alignment(map,rf.line(),a,b,e.complete,portal);
                if(gain<=0)continue;
                // Two brief recoveries within the same bore give one factor.
                float old=portal==last[i]?weight[i]:0;
                if(gain>old){
                    float extra=mass[i]*(gain-old)/(1+old);
                    increase+=extra;mass[i]+=extra;last[i]=portal;weight[i]=gain;
                }
            }
            if(increase>.005f*prior)++result.fades;
        }
        if(!result.fades)return {};
        float total=0;int peak=0;
        for(int i=0;i<N;++i){total+=mass[i];if(mass[i]>mass[peak])peak=i;}
        result.evidence=total/prior;
        // Preserve the two strongest separated timing peaks. Each piece carries
        // its integrated mass. A valley is a poor location for a train marker.
        int valley=N;float height=0;
        if(split)for(int i=1;i<N-1;++i){
            if(i==peak || mass[i]<mass[i-1] || mass[i]<mass[i+1] || mass[i]<=height)continue;
            int k=int(std::min_element(mass+std::min(i,peak),mass+std::max(i,peak)+1)-mass);
            if(mass[k]<.75f*mass[i]){valley=k;height=mass[i];}
        }
        auto moments=[&](int lo,int hi,TimingPeak& p){
            float w=0,x=0,xx=0;
            for(int i=lo;i<hi;++i){float t=(i-Half)*Step;w+=mass[i];x+=mass[i]*t;xx+=mass[i]*t*t;}
            p.shift=x/w;p.sigma=sqrtf(std::max(25.f,xx/w-p.shift*p.shift));return w/total;
        };
        if(valley<N){
            float left=moments(0,valley,result.main);
            result.tail=moments(valley,N,result.other);
            if(peak>=valley){std::swap(result.main,result.other);result.tail=left;}
            if(result.tail>=.03f && result.tail<=.97f)return result;
        }
        result.tail=0;moments(0,N,result.main);
        return result;
    }
};
}
