// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_record.hpp"
#include "route_evidence.hpp"
#include "regular_week.hpp"
#include <memory>
#include <new>

namespace ridebook {
inline uint16_t u16(const uint8_t* p){return p[0]|uint16_t(p[1])<<8;}
inline uint32_t u32(const uint8_t* p){return u16(p)|uint32_t(u16(p+2))<<16;}
inline uint64_t u64(const uint8_t* p){return u32(p)|uint64_t(u32(p+4))<<32;}
struct Event {uint32_t station,utc;bool departure;};
struct Evidence {
    static constexpr unsigned Limit=12;Event items[Limit]{};unsigned n=0;
    bool add(Event e){
        if(!e.utc || !e.station || (n && items[n-1].utc>=e.utc))return false;
        if(n==Limit){std::memmove(items+1,items+2,(Limit-2)*sizeof(Event));--n;}
        items[n++]=e;return true;
    }
};
// A train's prior density at a given delay, relative to its on-time peak.
// Integrate the linear pieces over the observation's along-track time interval.
struct SchedulePrior {
    static constexpr int Early=300,Late=3600;
    static float density(float t){return std::max(0.f,1.f+(t<0?t/Early:-t/Late));}
    static float overlap(float t,float radius){
        if(!(radius>.25f))return density(t);
        auto area=[&](float lo,float hi){
            float a=std::max(lo,t-radius),b=std::min(hi,t+radius);
            return b>a?(b-a)*.5f*(density(a)+density(b)):0.f;
        };
        return (area(-Early,0)+area(0,Late))/(2*radius);
    }
};
// Time residuals come from observations only. A consistent delay costs less than changing delay
// to explain each point. Platform events have four votes; an interpolated passage has one.
struct RideRank {
    struct R {int seconds,weight;float radius;};R a[Trail::Limit+Evidence::Limit+1];unsigned n=0;int weights=0;
    void add(int v,int w,float radius=0){a[n++]={v,w,radius};weights+=w;}
    int score(){
        if(!n)return INT32_MAX;
        std::sort(a,a+n,[](R x,R y){return x.seconds<y.seconds;});unsigned j=0;int k=a[0].weight;
        while(2*k<weights){++j;k+=a[j].weight;}
        int med=a[j].seconds,dev=0;
        for(unsigned i=0;i<n;++i){
            int excess=std::abs(a[i].seconds-med)-int(a[i].radius);
            dev+=a[i].weight*std::clamp(excess,0,600);
        }
        // Apply the schedule prior once to the ride's fitted delay. Retain a
        // small outlier component for measured disruptions and manual recovery.
        float prior=SchedulePrior::overlap(med,a[j].radius);
        return int(lroundf(-600*logf(std::max(.0001f,prior))))+(4*dev+weights/2)/weights;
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
// A view into one run on its actual GTFS service day. It lives only for the current query.
struct RunPlan {
    const uint8_t* calls=nullptr;const Anchor* stations=nullptr;unsigned n=0;int64_t start=0;uint32_t clockBase=0;bool typical=false;
    const Anchor& stop(unsigned i)const{return stations[calls[6*i]];}
    int64_t arr(unsigned i)const{return start+u16(calls+6*i+2);}
    int64_t dep(unsigned i)const{return start+u16(calls+6*i+4);}
    uint32_t clock(int64_t absolute)const{return clockBase+uint32_t(absolute-start);}
    uint8_t flags(unsigned i)const{return calls[6*i+1];}
    bool active(uint32_t utc)const{return n && int64_t(utc)>=arr(0)-7200 && int64_t(utc)<=dep(n-1)+21600;}
    int eventCall(const Event& e)const{
        if(active(e.utc))for(unsigned i=0;i<n;++i)if(stop(i).id==e.station && !(flags(i)&3))return int(i);
        return -1;
    }
    Passage at(Position p,unsigned firstCall=0,bool forSearch=false)const{
        if(!active(p.utc) || !std::isfinite(p.chain) || p.chain<0 || firstCall>=n)return {};
        int dir=stop(n-1).chain>stop(0).chain?1:-1;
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
            // Interpolate a short relative interval: a float cannot represent epoch seconds accurately.
            auto expected=left+std::lround((along/span)*float(right-left));int64_t now=p.utc;
            return {Phase::Between,stop(i+1).id,int(now-expected),int(now-right),int(now-left),clock(expected),clock(right),p.spread*float(right-left)/span};
        }
        return {};
    }
};
class Timetable {
    const uint8_t *days=nullptr,*stat=nullptr,*runs=nullptr,*calls=nullptr,*strings=nullptr;
    unsigned nd=0,nr=0,nc=0,ns=0,calCount=0,calBytes=0;const uint8_t* calendar=nullptr;
    RunPlan materialize(const uint8_t* r,int64_t zero,bool typical)const{
        return {calls+6*u16(r+8),anchors,r[12],zero+u32(r+4),u32(r+4),typical};
    }
    const uint8_t* mask(const uint8_t* r)const{return calendar+u32(r)*(calBytes+12);}
    RunPlan dayPlan(unsigned run,unsigned day)const{
        auto r=runs+13*run;
        if(calendar?!(mask(r)[day/8]&(1u<<(day%8))):!(u32(r)&(1u<<day)))return {};
        return materialize(r,u32(days+8*day),false);
    }
    RunPlan usualPlan(unsigned run,LaterDay day)const{
        if(!calendar || !day.key || day.key<=u32(days+8*(nd-1)+4))return {};
        auto r=runs+13*run;if(!(mask(r)[calBytes+day.month]&(1u<<day.weekday)))return {};
        return materialize(r,day.start,true);
    }
    struct Group {uint16_t begin,end;uint32_t duration;};
    std::unique_ptr<uint16_t[]> order;std::unique_ptr<Group[]> groups;unsigned ng=0;
    unsigned endpoints(unsigned run)const{
        auto r=runs+13*run,c=calls+6*u16(r+8);return (unsigned(c[0])<<8)|c[6*(r[12]-1)];
    }
    uint32_t base(unsigned run)const{return u32(runs+13*run+4);}
    bool index(){
        order.reset(new(std::nothrow) uint16_t[nr]);if(!order)return false;
        for(unsigned i=0;i<nr;++i)order[i]=i;
        std::sort(order.get(),order.get()+nr,[this](unsigned a,unsigned b){
            auto ea=endpoints(a),eb=endpoints(b);return ea!=eb?ea<eb:base(a)!=base(b)?base(a)<base(b):a<b;});
        ng=1;for(unsigned i=1;i<nr;++i)ng+=endpoints(order[i])!=endpoints(order[i-1]);
        groups.reset(new(std::nothrow) Group[ng]);if(!groups)return false;
        unsigned g=0;for(unsigned i=0;i<nr;){
            unsigned begin=i,key=endpoints(order[i]);uint32_t duration=0;
            do{auto r=runs+13*order[i];auto c=calls+6*(u16(r+8)+r[12]-1);
                duration=std::max(duration,uint32_t(u16(c+4)));
            }while(++i<nr && endpoints(order[i])==key);
            groups[g++]={uint16_t(begin),uint16_t(i),duration};
        }
        return true;
    }
    bool goodText(unsigned off) const {
        return off<ns && strings[off] && (!off || !strings[off-1]) &&
               std::memchr(strings+off,0,std::min<unsigned>(ns-off,32))!=nullptr;
    }
public:
    const char* (*otherName)(uint32_t)=nullptr;
    static constexpr unsigned MaxStations=48;
    Anchor anchors[MaxStations]{};unsigned stations=0;uint32_t first=0,until=0,checksum=0;uint64_t tag=0;
    // RDT1 has fixed-width little-endian records; all pointers refer to mapped read-only flash.
    bool load(const uint8_t* p,size_t bytes){
        stations=0;tag=0;first=until=checksum=0;calendar=nullptr;calCount=calBytes=0;
        if(!p || bytes<34)return false;
        bool year=!std::memcmp(p,"RDT2",4);
        if((!year && std::memcmp(p,"RDT1",4)) || (year && bytes<38) || record_crc(p+8,bytes-8)!=u32(p+4))return false;
        nd=u16(p+24);auto na=u16(p+26);nr=u16(p+28);nc=u16(p+30);ns=u16(p+32);
        if(year){calCount=u16(p+34);calBytes=(nd+7)/8;if(!calCount || p[36]!=1 || p[37]!=1)return false;}
        unsigned header=year?38:34;size_t csize=size_t(calCount)*(calBytes+12);
        if(!nd || nd>(year?740u:32u) || !na || na>MaxStations || !nr || !nc || !ns || u32(p+8)>=u32(p+12) ||
           header+8*nd+csize+18*na+13*nr+6*nc+ns!=bytes)return false;
        days=p+header;if(year)calendar=days+8*nd;
        stat=days+8*nd+csize;runs=stat+18*na;calls=runs+13*nr;strings=calls+6*nc;
        for(unsigned i=0;i<nd;++i)if(i && u32(days+i*8)<=u32(days+(i-1)*8))return false;
        for(unsigned i=0;i<na;++i){
            auto a=stat+i*18;if(!u32(a) || !goodText(u16(a+16)))return false;
            anchors[i]={u32(a),float(int32_t(u32(a+4))),float(int32_t(u32(a+8))),float(int32_t(u32(a+12)))};
        }
        for(unsigned i=0;i<nc;++i){auto c=calls+6*i;if(c[0]>=na || c[1]>7 || u16(c+2)>u16(c+4))return false;}
        for(unsigned i=0;i<nr;++i){
            auto r=runs+i*13;unsigned at=u16(r+8);
            if((year?u32(r)>=calCount:(!u32(r) || (nd<32 && (u32(r)>>nd)))) || u32(r+4)>172800 || !goodText(u16(r+10)) ||
               r[12]<2 || at+r[12]>nc)return false;
            auto c=calls+6*at;int dir=anchors[c[6*(r[12]-1)]].chain>anchors[c[0]].chain?1:-1;
            for(unsigned k=1;k<r[12];++k,c+=6)if(u16(c+8)<u16(c+4) || (anchors[c[6]].chain-anchors[c[0]].chain)*dir<=0)return false;
        }
        if(!index())return false;
        first=u32(p+8);until=u32(p+12);tag=u64(p+16);checksum=u32(p+4);stations=na;return true;
    }
    bool published(uint32_t utc)const{return stations && utc>=first && utc<until;}
    bool typical(uint32_t utc)const{return calendar && stations && utc>=until;}
    bool covers(uint32_t utc)const{return published(utc) || typical(utc);}
    const char* name(uint32_t id) const {
        for(unsigned i=0;i<stations;++i)if(anchors[i].id==id)return (const char*)strings+u16(stat+i*18+16);
        if(otherName){auto n=otherName(id);if(n)return n;}
        return "Unknown station";
    }
    const char* label(int run)const{return stations && unsigned(run)<nr?(const char*)strings+u16(runs+13*run+10):"";}
    RunPlan plan(RunKey key)const{
        if(!stations || unsigned(key.run)>=nr)return {};
        unsigned l=0,h=nd;while(l<h){unsigned m=(l+h)/2;if(u32(days+8*m+4)<key.date)l=m+1;else h=m;}
        if(l<nd && u32(days+8*l+4)==key.date)return dayPlan(key.run,l);
        return usualPlan(key.run,swissLaterKey(key.date));
    }
    // Manual searches use the published dates, including calls across service midnight.
    template<class Offer> void visitRuns(uint32_t from,uint32_t until,Offer offer)const{
        for(unsigned d=0;d<nd;++d){
            uint32_t zero=u32(days+8*d);
            if(zero>until || int64_t(zero)+172800+65535<from)continue;
            for(unsigned i=0;i<nr;++i){
                auto p=dayPlan(i,d);
                if(p.n && p.dep(0)<=until && p.dep(p.n-1)>=from)
                    offer(RunKey{int(i),u32(days+8*d+4)},p);
            }
        }
    }
    size_t indexBytes()const{return stations?nr*sizeof(uint16_t)+ng*sizeof(Group):0;}
    // Count every survivor; the cursor only bounds the page kept in RAM. The known train gets the
    // longer delay window only after two observed stations have corroborated its identity.
    TrainList match(const Evidence& h,const Trail& trail,Position p,Service known={},
                    TrainList::Item after={},RunKey wanted={})const{
        TrainList out;uint32_t now=p.utc?p.utc:h.n?h.items[h.n-1].utc:0;
        if(!now || !covers(now) || (p.utc && (!std::isfinite(p.chain) || p.chain<0)))return out;
        float here=p.chain;
        if(!p.utc){unsigned i=0;while(i<stations && anchors[i].id!=h.items[h.n-1].station)++i;
            if(i==stations)return out;
            here=anchors[i].chain;
        }
        bool distinct=false;for(unsigned i=1;i<h.n;++i)distinct|=h.items[i].station!=h.items[0].station;
        // Allow delay to change through a station approach and dwell. A track endpoint or a
        // witnessed pass separates many trains whose event residuals differ by just a minute.
        const int tol=h.n?180+int(std::min(240u,(h.items[h.n-1].utc-h.items[0].utc)/15)):0;
        bool timed=bool(p.utc),comparable=true,tie=false;int minM=0,maxM=0,best=INT32_MAX;RunKey closest;
        auto examine=[&](RunKey key,const RunPlan& q,bool keep){
            ++out.examined;RideRank evidence;int call=-1,delay=0,order=-1,low=0,high=0;
            for(unsigned j=0;j<h.n;++j){
                auto e=h.items[j];int k=q.eventCall(e),seq=k*2+int(e.departure);
                if(k<0 || seq<=order)return;
                delay=int(int64_t(e.utc)-(e.departure?q.dep(k):q.arr(k)));
                if(delay < -480 || delay>(keep?21600:SchedulePrior::Late))return;
                low=j?std::min(low,delay):delay;high=j?std::max(high,delay):delay;
                if(!keep && high-low>tol)return;
                evidence.add(delay,4);call=k;order=seq;
            }
            if(trail.passed)for(unsigned j=0;j<q.n;++j){
                if(!q.flags(j) && (trail.passed&(uint64_t(1)<<q.calls[6*j])))return;
            }
            auto fits=[&](Position pos,unsigned first,bool score){
                auto at=q.at(pos,first,true);if(at.phase==Phase::Unknown)return false;
                int earliest=at.phase==Phase::Between?at.lower:at.seconds;
                int latest=at.phase==Phase::Between?at.upper:at.seconds;
                if(earliest>(keep?21600:5400) || latest< -900)return false;
                if(score){auto exact=q.at(pos,first);bool usable=exact.phase==Phase::Between;
                    if(exact.phase==Phase::Platform)for(unsigned j=first;j<q.n;++j)if(q.stop(j).id==exact.toward){usable=!(q.flags(j)&1);break;}
                    if(usable)evidence.add(exact.seconds,1,exact.radius);}
                return true;
            };
            for(unsigned i=0;i<trail.n;++i)if(!fits(trail.points[i],0,trail.points[i].utc!=p.utc))return;
            if(p.utc && !fits(p,unsigned(std::max(0,call)),true))return;
            int16_t minutes=INT16_MIN;
            auto at=p.utc?q.at(p,unsigned(std::max(0,call))):Passage{};
            if(at.phase==Phase::Between){
                minutes=int16_t((at.seconds>=0?at.seconds+30:at.seconds-30)/60);
                minM=out.total?std::min(minM,int(minutes)):minutes;maxM=out.total?std::max(maxM,int(minutes)):minutes;
            }else timed=false;
            int rank=evidence.score();
            if(!evidence.n)comparable=false;
            else if(rank<best){best=rank;closest=key;tie=false;}else if(rank==best)tie=true;
            out.offer({key,q.stop(q.n-1).id,rank,minutes},after);out.includes|=sameRun(key,wanted);
            if(out.total==1 && (distinct || (p.utc && trail.moving()) || sameRun(known,key))){
                static_cast<RunKey&>(out.service)=key;out.service.call=call;out.service.delay=delay;
                out.service.confirmed=distinct || keep;
            }else out.service={};
        };
        bool held=known.confirmed && known.run>=0;
        if(held){auto q=plan(known);if(q.active(now))examine(known,q,true);}
        // A corridor pack owns a short service-day calendar. Search only endpoint groups that
        // cross the fix, in the measured direction, and binary-seek their departure-time window.
        auto scan=[&](unsigned d,LaterDay later,uint32_t date,int64_t zero){
            int64_t t=int64_t(now)-zero;if(t < -900 || t>172800+65535+5400)return;
            for(unsigned j=0;j<ng;++j){
                auto g=groups[j];auto ends=endpoints(order[g.begin]);
                float a=anchors[ends>>8].chain,b=anchors[ends&255].chain;
                if(here<std::min(a,b)-315 || here>std::max(a,b)+315 || (p.dir && (b-a)*p.dir<=0))continue;
                auto end=order.get()+g.end;
                auto i=std::lower_bound(order.get()+g.begin,end,t-g.duration-5400,
                                        [this](unsigned r,int64_t minimum){return base(r)<minimum;});
                for(;i!=end && base(*i)<=t+900;++i){
                    auto q=later.key?usualPlan(*i,later):dayPlan(*i,d);if(!q.n)continue;
                    RunKey key{int(*i),date};
                    if(!(held && sameRun(known,key)))examine(key,q,false);
                }
            }
        };
        for(unsigned d=0;d<nd;++d)scan(d,{},u32(days+8*d+4),u32(days+8*d));
        if(typical(now)){
            int today=int(now/86400);for(int d=today-3;d<=today+1;++d){auto day=swissLaterDay(d);
                if(day.key>u32(days+8*(nd-1)+4))scan(0,day,day.key,day.start);}
        }
        out.service.candidates=out.total;
        if(out.service.run<0 && comparable && !tie)out.service.guess=closest; // display only; never pin or archive a guess
        if(out.total>1 && timed){out.service.estimateAt=p.utc;out.service.lowMinutes=minM;out.service.highMinutes=maxM;}
        return out;
    }
};
}
