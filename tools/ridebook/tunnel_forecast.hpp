// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_session.hpp"
namespace ridebook {
// Only receiver measurements create anchors. Forecasts are for the display.
struct TunnelAnchor {Position fix{};uint32_t at=0,station=0,observed=0;float mps=0;};
struct Forecast {bool ok=false,platform=false;float chain=0,speed=0;int dir=0,next=-1,delay=0;uint32_t atStation=0;};
inline int dwell(const RunPlan& q,unsigned i){
    if(i+1==q.n || q.flags(i)&2)return 0;
    int printed=int(q.dep(i)-q.arr(i));return printed?printed:(q.flags(i)&4)?0:60;
}
inline Forecast forecast(const RunPlan& q,const TunnelAnchor& a,uint32_t now,float lag=NAN){
    Forecast out;
    if(q.n<2 || !a.fix.utc || !q.active(a.fix.utc) || q.typical || !std::isfinite(a.fix.chain) || a.mps<0)return out;
    int dir=q.stop(q.n-1).chain>q.stop(0).chain?1:-1;float s=a.fix.chain;
    if((a.fix.dir && a.fix.dir!=dir) || dir*(s-q.stop(0).chain)<-85 || dir*(s-q.stop(q.n-1).chain)>85)return out;
    int i=-1;bool platform=false;
    for(unsigned j=0;j<q.n;++j){
        if(a.mps<1 && !(q.flags(j)&2) && (a.station==q.stop(j).id || (!a.station && fabsf(s-q.stop(j).chain)<=65))){
            i=j;platform=true;s=q.stop(j).chain;break;}
        if(dir*(s-q.stop(j).chain)>=0)i=j;
    }
    if(i<0 || (a.mps<1 && !platform) || (a.fix.stationOnly && !platform))return out;
    float t=(now-a.at)*.001f,used=0,vel=a.mps;
    bool firstLeg=true;
    auto arrival=[&](unsigned next,float eta){
        // Report the next passenger call. A timing point can end a leg without a dwell.
        while(next+1<q.n && (q.flags(next)&2)){eta+=float(q.arr(next+1)-q.dep(next));++next;}
        out.next=next;out.delay=int(lroundf(eta))-int(q.arr(next)-a.fix.utc);
    };
    for(;unsigned(i)<q.n;++i){
        out={true,platform,s,0,dir,-1,0,platform?q.stop(i).id:0u};
        if(unsigned(i+1)==q.n){arrival(i,used);return out;}
        if(platform){
            float remaining=float(std::max(0,dwell(q,i)-int(used==0 && a.station==q.stop(i).id?a.observed:0)));
            if(!(q.flags(i)&6))remaining=std::max(remaining,float(q.dep(i)-a.fix.utc)-used);
            if(firstLeg && std::isfinite(lag) && used==0)remaining=std::max(remaining,float(q.dep(i)-a.fix.utc)+lag);
            if(t<used+remaining){arrival(i+1,used+remaining+float(q.arr(i+1)-q.dep(i)));return out;}
            used+=remaining;vel=0;platform=false;
        }
        float span=dir*(q.stop(i+1).chain-q.stop(i).chain),distance=dir*(q.stop(i+1).chain-s);
        auto runtime=q.arr(i+1)-q.dep(i);
        if(!(span>0) || runtime<=0 || ((q.flags(i)|q.flags(i+1))&1))return {};
        float mean=span/float(runtime),dur=std::max(.01f,distance/mean);
        if(firstLeg && !used && distance>0 && std::isfinite(lag)){
            // Keep the measured position at the anchor. Adjust arrival using independently estimated delay.
            float eta=float(q.arr(i+1)-a.fix.utc)+lag;
            dur=std::clamp(eta,std::max(.01f,.55f*dur),std::max(.01f,2.f*dur));mean=distance/dur;
        }
        firstLeg=false;
        if(t<used+dur){
            float dt=t-used,u=dt/dur,tau=std::min(18.f,.25f*dur),ex=expf(-dt/tau);
            float dv=std::isfinite(vel)?std::clamp(vel,0.f,2*mean)-mean:0.f;
            out.platform=false;out.atStation=0;out.chain=s+dir*std::clamp(mean*dt+dv*tau*(1-ex)*(1-u),0.f,distance);
            out.speed=std::max(0.f,mean+dv*(ex*(1-u)-tau*(1-ex)/dur));
            arrival(i+1,used+dur);return out;
        }
        used+=dur;s=q.stop(i+1).chain;platform=!(q.flags(i+1)&2);vel=mean;
    }
    return {};
}
inline Forecast scheduleCoast(const Timetable& tt,const RideSession& ride,const TunnelAnchor& a,uint32_t now){
    if(!a.fix.utc)return {};
    auto ref=ride.reference(); // A pin, a confirmed run, or a single survivor supported by movement.
    if(ref.run>=0)return forecast(tt.plan(ref),a,now);
    auto& set=ride.coast;
    if(set.n<2 || set.n!=ride.service.candidates || (!a.fix.dir && !a.station))return {};
    Forecast first;uint32_t next=0;float low=INFINITY,high=-INFINITY,slow=INFINITY,fast=0;
    for(unsigned j=0;j<set.n;++j){
        auto q=tt.plan(set.keys[j]);auto f=forecast(q,a,now);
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
