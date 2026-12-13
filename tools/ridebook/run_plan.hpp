// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_record.hpp"
#include "route_evidence.hpp"
#include "regular_week.hpp"
#include "leg_speed.hpp"

namespace ridebook {
inline uint16_t u16(const uint8_t* p){return p[0]|uint16_t(p[1])<<8;}
inline uint32_t u32(const uint8_t* p){return u16(p)|uint32_t(u16(p+2))<<16;}
inline uint64_t u64(const uint8_t* p){return u32(p)|uint64_t(u32(p+4))<<32;}
// A platform sighting locates the rider. Only a witnessed rail approach
// can also time the arrival of the train.
struct Event {uint32_t station,utc;bool departure;bool presenceOnly=false;};
struct Evidence {
    static constexpr unsigned Limit=12;Event items[Limit]{};unsigned n=0;
    bool add(Event e){
        if(!e.utc || !e.station || (n && items[n-1].utc>=e.utc))return false;
        if(n==Limit){std::memmove(items+1,items+2,(Limit-2)*sizeof(Event));--n;}
        items[n++]=e;return true;
    }
};
// Relative running-time density. Each side of the on-time peak has
// area Early/2. Keep the peak continuous, with a long, light late tail.
struct SchedulePrior {
    static constexpr int Early=300,Late=3600,Knee=4*Early/5;
    static constexpr float Shoulder=float(Early-Knee)/Late;
    static float density(float t){
        if(t<=0)return std::max(0.f,1+t/Early);
        if(t<=Knee)return 1-(1-Shoulder)*t/Knee;
        return std::max(0.f,Shoulder*(Late-t)/(Late-Knee));
    }
    static float cdf(float t){
        if(t<=0){float f=density(t);return .5f*f*f;}
        if(t<=Knee)return .5f+t*(1+density(t))/(2*Early);
        return 1-density(t)*(Late-t)/(2*Early);
    }
    static float quantile(float p){
        if(p<=.5f)return Early*(sqrtf(std::max(0.f,2*p))-1);
        if(p>=cdf(Knee))return Late-sqrtf(std::max(0.f,1-p)*(2*Early)*(Late-Knee)/Shoulder);
        float area=(p-.5f)*Early;
        return 2*area/(1+sqrtf(std::max(0.f,1-2*(1-Shoulder)*area/Knee)));
    }
    static float overlap(float t,float radius){
        if(!(radius>.25f))return density(t);
        // Integrate locally to retain precision for a small interval in the tail.
        auto area=[&](float lo,float hi){
            float a=std::max(lo,t-radius),b=std::min(hi,t+radius);
            return b>a?(b-a)*.5f*(density(a)+density(b)):0.f;
        };
        return (area(-Early,0)+area(0,Knee)+area(Knee,Late))/(2*radius);
    }
};
struct RunKey {int run=-1;uint32_t date=0;};
inline bool sameRun(RunKey a,RunKey b){return a.run==b.run && a.date==b.date;}
struct Service:RunKey {RunKey guess;int delay=0,call=-1;uint32_t candidates=0,estimateAt=0;int lowMinutes=0,highMinutes=0;bool confirmed=false;};
enum class Phase {Unknown,Platform,Between};
struct Passage {
    Phase phase=Phase::Unknown;uint32_t toward=0;int seconds=0;
    int lower=0,upper=0; // now minus the next arrival / previous departure, in seconds
    uint32_t hereClock=0,nextClock=0; // seconds on the printed GTFS service-day clock
    float radius=0; // along-track uncertainty in seconds
};
struct TrainList {
    static constexpr unsigned Limit=16;
    struct Item {RunKey key;uint32_t toward=0;int rank=0;int16_t minutes=INT16_MIN;};
    Item items[Limit]{};unsigned n=0,total=0,skipped=0,examined=0;
    Service service;bool includes=false;
    static bool before(const Item& a,const Item& b){
        return a.rank!=b.rank?a.rank<b.rank:a.key.date!=b.key.date?a.key.date<b.key.date:a.key.run<b.key.run;
    }
    void offer(Item item,Item after){
        ++total;
        if(after.key.run>=0 && !before(after,item)){++skipped;return;}
        unsigned at=n;while(at && before(item,items[at-1]))--at;
        if(at==Limit)return;
        if(n<Limit)++n;
        for(unsigned j=n-1;j>at;--j)items[j]=items[j-1];
        items[at]=item;
    }
    bool more()const{return skipped+n<total;}
    unsigned rows(bool manual)const{return n+1+unsigned(manual)+unsigned(more() || skipped);}
};
// A bounded read of dated calls from a timetable with 32-bit clocks.
// The station index in this view is the call index, including reversals.
struct DatedCall {
    uint32_t arrival,departure;
    uint8_t flags;
    const char* name;
};
// A view into one run on its actual GTFS service day. It lives only for the current query.
struct RunPlan {
    const uint8_t* calls=nullptr;const Anchor* stations=nullptr;unsigned n=0;int64_t start=0;uint32_t clockBase=0;bool typical=false;
    const uint8_t* advance=nullptr;
    const LineLimits* limits=nullptr;
    const DatedCall* dated=nullptr;
    int direction()const{return stop(n-1).chain>stop(0).chain?1:-1;}
    float ceiling(float chain)const{
        if(!limits)return LegSpeed::Top;
        int dir=direction();return limits->direction(dir)->speed(dir*chain);
    }
    unsigned index(unsigned i)const{return dated?i:calls[6*i];}
    const Anchor& stop(unsigned i)const{return stations[index(i)];}
    int64_t publishedArr(unsigned i)const{return dated?dated[i].arrival:start+u16(calls+6*i+2);}
    int64_t arr(unsigned i)const{return publishedArr(i)-(advance && i && i+1<n?advance[i]:0);}
    int64_t dep(unsigned i)const{return dated?dated[i].departure:start+u16(calls+6*i+4);}
    uint32_t clock(int64_t absolute)const{return clockBase+uint32_t(absolute-start);}
    uint8_t flags(unsigned i)const{return dated?dated[i].flags:calls[6*i+1];}
    // A passing point joins two timed legs at one speed. A passenger
    // call joins them at rest. The two adjacent distances bound the speed
    // even when a short timing section borders a much faster one.
    float passageSpeed(unsigned i,float rate)const{
        if(!(flags(i)&2))return 0;
        float v=ceiling(stop(i).chain);
        auto limit=[&](unsigned j,float a){
            float d=fabsf(stop(j+1).chain-stop(j).chain);
            float seconds=std::max(1.f,float(arr(j+1)-dep(j)));
            v=std::min(v,std::min(rate*d/seconds,sqrtf(2*a*d)));
        };
        if(i)limit(i-1,LegSpeed::Power);
        if(i+1<n)limit(i,LegSpeed::Brake);
        return v;
    }
    LegSpeed profile(unsigned i,float rate=1,float through=NAN)const{
        int dir=direction();
        auto leg=LegSpeed::scheduled(fabsf(stop(i+1).chain-stop(i).chain),float(arr(i+1)-dep(i))/rate,
                                     passageSpeed(i,rate),passageSpeed(i+1,rate),
                                     limits?limits->direction(dir):nullptr,dir*stop(i).chain);
        // A slow approach can reach a timing point below its target
        // speed. Continue at the speed actually reached on this path.
        if(std::isfinite(through) && fabsf(leg.start-through)>.01f)return leg.remaining(leg.span,through,NAN);
        return leg;
    }
    // Negative log prior for this alignment, independent of the train's
    // observed delay. Compare the fastest possible run with the published
    // interval. An inferred dwell must not make a branch impossible.
    float routeCost(unsigned i)const{
        if(!limits || i+1>=n || ((flags(i)|flags(i+1))&3))return 0;
        float budget=float(publishedArr(i+1)-dep(i));
        if(budget<=0)return 0;
        int dir=direction();auto track=limits->direction(dir);
        float a=dir*stop(i).chain,b=dir*stop(i+1).chain;
        if(!track->binds(a,b,LegSpeed::Top))return 0;
        float fastest=LegSpeed::scheduled(b-a,0,0,0,track,a).duration;
        // A little spare time is common. Prefer the tighter fit weakly
        // (odds below 1.65:1). A shortfall is stronger evidence, but an
        // incorrect speed tag or a rounded clock can still explain it.
        if(fastest<=budget)return .5f*(1-fastest/budget);
        float z=(fastest-budget)/(30+.02f*budget);
        return std::min(log1pf(z*z),3.4f);
    }
    float routeCostAt(Position p)const{
        if(!limits || n<2 || !std::isfinite(p.chain))return 0;
        int dir=direction();unsigned i=0;
        // At an interchange the outbound leg distinguishes the routes.
        while(i+2<n && dir*(stop(i+1).chain-p.chain)<=315)++i;
        return routeCost(i);
    }
    bool active(uint32_t utc)const{return n && int64_t(utc)>=arr(0)-7200 && int64_t(utc)<=dep(n-1)+21600;}
    int eventCall(const Event& e)const{
        if(!e.presenceOnly && active(e.utc))for(unsigned i=0;i<n;++i)if(stop(i).id==e.station && !(flags(i)&3))return int(i);
        return -1;
    }
    Passage at(Position p,unsigned firstCall=0,bool forSearch=false)const{
        if(!active(p.utc) || !std::isfinite(p.chain) || p.chain<0 || firstCall>=n)return {};
        int dir=direction();
        if(p.dir && p.dir!=dir)return {};
        // In the platform zone arrival and departure are distinct events. Give the meter priority there.
        constexpr float platform=315;
        for(unsigned i=firstCall;i<n;++i){
            if(std::fabs(p.chain-stop(i).chain)<=platform && (!p.stationOnly || (p.stationOnly==stop(i).id && !(flags(i)&2)))){
                int64_t now=p.utc;return {Phase::Platform,stop(i).id,int(now-std::clamp(now,arr(i),dep(i)))};
            }
        }
        if(p.stationOnly)return {};
        for(unsigned i=firstCall;i+1<n;++i){
            float a=stop(i).chain,b=stop(i+1).chain,along=(p.chain-a)*dir,span=(b-a)*dir;
            if(along<=0 || along>=span)continue;
            // Approximate/untimed calls cannot anchor this estimate. An exact passing time can.
            int64_t left=dep(i),right=arr(i+1);
            if(!forSearch && (((flags(i)|flags(i+1))&1) || right<=left))return {};
            // The broad search uses only the two bounds. For timing and
            // likelihoods invert the same motion that drives the map.
            int64_t now=p.utc;
            if(forSearch)return {Phase::Between,stop(i+1).id,0,int(now-right),int(now-left)};
            auto leg=profile(i);
            auto passage=leg.passage(along);
            float radius=p.spread/std::max(1.f,passage.mps);
            auto expected=left+std::lround(passage.seconds);
            return {Phase::Between,stop(i+1).id,int(now-expected),int(now-right),int(now-left),clock(expected),clock(right),radius};
        }
        return {};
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
}
