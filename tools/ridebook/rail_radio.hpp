// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "tunnel_forecast.hpp"
namespace ridebook {
// RF01: exact end chainages of contiguous mapped states, in travel-book line order.
class RailPortals {
    const uint8_t *offset=nullptr,*rows=nullptr;unsigned lines=0;
public:
    enum {Unknown=0,Open=1,Bore=2};
    struct Span{float lo,hi;unsigned kind;};
    unsigned count(int line)const{return unsigned(line)<lines?u16(offset+2*(line+1))-u16(offset+2*line):0;}
    Span span(int line,unsigned i)const{auto p=rows+5*(u16(offset+2*line)+i);float lo=0,hi;
        if(i)std::memcpy(&lo,p-5,4);
        std::memcpy(&hi,p,4);return {lo,hi,p[4]};}
    Span at(int line,float chain)const{
        unsigned l=0,r=count(line);if(!(chain>=0) || !r)return {0,0,Unknown};
        while(l<r){unsigned m=(l+r)/2;if(span(line,m).hi<=chain)l=m+1;else r=m;}
        return l<count(line)?span(line,l):Span{0,0,Unknown};
    }
    bool open(const uint8_t* b,size_t bytes,uint32_t book,uint32_t map,unsigned n){
        *this={};size_t head=18+2*(n+1);if(!b || !n || n>128 || bytes<head || (bytes-head)%5 || std::memcmp(b,"RF01",4) ||
            record_crc(b+8,bytes-8)!=u32(b+4) || book!=u32(b+8) || map!=u32(b+12) || u16(b+16)!=n)return false;
        auto o=b+18;unsigned cap=(bytes-head)/5;if(u16(o) || u16(o+2*n)!=cap)return false;
        for(unsigned j=0;j<n;++j){unsigned l=u16(o+2*j),r=u16(o+2*j+2);if(r<=l || r>cap)return false;
            float last=0;for(;l<r;++l){auto p=b+head+5*l;float end;std::memcpy(&end,p,4);
                if(!(end>last && end<1000000) || p[4]>Bore)return false;
                last=end;}}
        offset=o;rows=b+head;lines=n;return true;
    }
};
enum class RFLevel {Missing,Middle,Strong,Weak};
inline RFLevel reception(unsigned groups,int listed,int seen,int good,int quality){
    if(!groups || good<0 || good>seen || seen>listed || quality<0 || quality>6)return RFLevel::Missing;
    if(seen>=4 && ((quality>=1 && quality<=5) || good>=2))return RFLevel::Strong;
    return (quality==0 || quality==6) && seen<=2?RFLevel::Weak:RFLevel::Middle;
}
struct Fade {TunnelAnchor before{};uint32_t inLo=0,inHi=0,outLo=0,outHi=0;};
class Fades {
    RFLevel kind=RFLevel::Missing;uint32_t last=0,since=0,strong=0,weak=0;bool live=false,baseline=false,pending=false;
    TunnelAnchor prior{};Fade open{};
public:
    bool feed(uint32_t t,RFLevel next,const TunnelAnchor& independent,Fade& result){
        if(live && t==last)return false;
        if((live && t-last>12000) || next==RFLevel::Missing)*this={};
        if(next==RFLevel::Missing)return false;
        last=t;live=true;if(next!=kind){kind=next;since=t;}
        if(kind==RFLevel::Weak){weak=t;if(!pending && baseline && since-strong<=30000 && t-since>=15000){
            open={prior,strong,since,0,0};pending=true;}}
        if(kind==RFLevel::Strong && t-since>=10000){baseline=true;strong=t;prior=independent;
            if(pending){pending=false;if(since-weak<=30000 && since-open.inHi<=3600000){
                open.outLo=weak;open.outHi=since;result=open;return true;}}}
        return false;
    }
};
struct RFClock {
    const RunPlan& q;int dir;
    explicit RFClock(const RunPlan& plan):q(plan),dir(q.n>=2 && q.stop(q.n-1).chain>q.stop(0).chain?1:-1){}
    float arr(unsigned i)const{return float(q.arr(i)-q.start);}float dep(unsigned i)const{return float(q.dep(i)-q.start);}
    bool exact()const{if(q.n<2 || q.typical)return false;for(unsigned i=0;i<q.n;++i){
        if((q.flags(i)&1) || (i && (arr(i)<=dep(i-1) || dir*(q.stop(i).chain-q.stop(i-1).chain)<=0)))return false;}return true;}
    struct Band {float lo=0,hi=-1;};
    Band time(float s)const{for(unsigned i=0;i<q.n;++i){auto at=q.stop(i).chain;
        if(fabsf(at-s)<.01f)return {arr(i),dep(i)};
        if(i && dir*(s-q.stop(i-1).chain)>0 && dir*(at-s)>0){float u=(s-q.stop(i-1).chain)/(at-q.stop(i-1).chain);
            float t=dep(i-1)+u*(arr(i)-dep(i-1));return {t,t};}}
        return {};}
    float chain(float t)const{if(t<arr(0))return -1;for(unsigned i=0;i<q.n;++i){
        if(t<=dep(i))return q.stop(i).chain;
        if(i+1<q.n && t<arr(i+1)){float u=(t-dep(i))/(arr(i+1)-dep(i));return q.stop(i).chain+u*(q.stop(i+1).chain-q.stop(i).chain);}}
        return -1;}
};
class RailRadio {
public:
    static constexpr unsigned Limit=8;
private:
    Fade events[Limit]{};Fades receiver;int route=-1;unsigned n=0;
    static float residual(float t,float l,float r){return std::max({0.f,l-t,t-r});}
    int support(const RunPlan& q,const RailPortals& map)const{
        RFClock c(q);if(!c.exact())return -1;
        // earliest[k] is the earliest tunnel index that can explain k observations in this direction.
        int earliest[Limit+1];std::fill_n(earliest,Limit+1,INT32_MAX);earliest[0]=-1;unsigned high=0,np=map.count(route);if(!np)return -1;
        for(unsigned e=0;e<n;++e){auto& f=events[e];auto& a=f.before;auto anchor=c.time(a.fix.chain);
            if(!q.active(a.fix.utc) || (a.fix.dir && a.fix.dir!=c.dir) || anchor.hi<anchor.lo || f.outHi-a.at>7200000)return -1;
            float base=std::clamp(float(int64_t(a.fix.utc)-q.start),anchor.lo,anchor.hi);
            auto when=[&](uint32_t t){return base+float(t-a.at)*.001f;};
            float il=when(f.inLo),ih=when(f.inHi),ol=when(f.outLo),oh=when(f.outHi),a0=c.chain(il),b0=c.chain(oh);
            if(a0<0 || b0<0)return -1;
            int next[Limit+1];std::copy_n(earliest,high+1,next);next[high+1]=INT32_MAX;
            for(unsigned j=0;j<np;++j){auto seg=map.span(route,j);
                if(!seg.kind && std::min(a0,b0)<seg.hi && std::max(a0,b0)>seg.lo)return -1;
                if(seg.kind!=RailPortals::Bore || !j || j+1==np || map.span(route,j-1).kind!=RailPortals::Open || map.span(route,j+1).kind!=RailPortals::Open)continue;
                auto ent=c.time(c.dir>0?seg.lo:seg.hi),ext=c.time(c.dir>0?seg.hi:seg.lo);float dur=ext.hi-ent.lo;
                if(ent.hi<ent.lo || ext.hi<ext.lo || dur<=0)continue;
                // The delay mean survives a long gap. Give older anchors a wider portal-time window.
                float margin=45+std::min(60.f,.08f*dur)+.5f*sqrtf(float(f.inLo-a.at)*.001f);
                if(residual(ent.lo,il,ih)>margin || residual(ext.hi,ol,oh)>margin || residual(dur,ol-ih,oh-il)>std::min(120.f,15+.22f*dur))continue;
                int order=c.dir>0?int(j):int(np-1-j);
                for(unsigned k=0;k<=high;++k)if(order>earliest[k])next[k+1]=std::min(next[k+1],order);
            }
            if(next[high+1]!=INT32_MAX)++high;
            std::copy_n(next,high+1,earliest);
        }return int(high);
    }
public:
    void interrupt(){receiver={};}unsigned pairs()const{return n;}
    int matches(const RunPlan& q,const RailPortals& map)const{return support(q,map);}
    bool sample(uint32_t now,RFLevel level,int line,const TunnelAnchor& before){
        if(line!=route){*this={};route=line;}if(line<0)return false;
        Fade f;if(!receiver.feed(now,level,before,f) || !f.before.fix.utc || f.outHi-f.before.at>7200000)return false;
        while(n && (n==Limit || now-events[0].outHi>7200000)){std::move(events+1,events+n,events);--n;}
        events[n++]=f;return true;
    }
    RunKey vote(const Timetable& tt,const CoastKeys& set,unsigned total,const RailPortals& map,uint32_t now)const{
        if(n<2 || set.n!=total || total<2 || now-events[n-1].outHi>1800000)return {};
        int best=-1,second=-1;RunKey key;
        for(unsigned j=0;j<set.n;++j){int k=support(tt.plan(set.keys[j]),map);if(k<0)return {};
            if(k>best){second=best;best=k;key=set.keys[j];}else second=std::max(second,k);}
        return best>=2 && 2*best>int(n) && best>second?key:RunKey{};
    }
};
}
