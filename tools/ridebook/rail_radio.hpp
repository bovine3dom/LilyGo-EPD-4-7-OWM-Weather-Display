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
    struct End {float chain;unsigned kind;};
private:
    const End* path=nullptr;
    unsigned ends=0;
public:
    // The aligned, resident form represents one directed path, line zero.
    bool bind(const End* p,unsigned n){
        *this={};
        if(!p || !n)return false;
        for(unsigned i=0;i<n;++i)
            if(!std::isfinite(p[i].chain) || !(p[i].chain>(i?p[i-1].chain:0.f)) || p[i].kind>Bore)return false;
        path=p;ends=n;return true;
    }
    unsigned count(int line)const{
        if(path)return line==0?ends:0;
        return unsigned(line)<lines?u16(offset+2*(line+1))-u16(offset+2*line):0;
    }
    Span span(int line,unsigned i)const{
        if(path)return {i?path[i-1].chain:0,path[i].chain,path[i].kind};
        auto p=rows+5*(u16(offset+2*line)+i);float lo=0,hi;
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
// Keep a short replay window for a newly chosen train. Older observations
// survive in the conditional trajectory weights of each active service.
struct RadioSample {
    uint32_t at;
    float contrast,weight;
    float screening=.12f,memory=1800;
    float portalM=45,surveySeconds=5;
    // cover and surface are fractions of the cell. Unmapped parts keep
    // unit likelihood. Both reception channels have nonzero support.
    float likelihood(float cover,float surface)const{
        return powf(1+contrast*(cover-surface),weight);
    }
};
// Live observations use a short ring. A fixed-lag update can also pass
// the exact chronological block that previously reached a selected run.
struct RadioSeries {
    const RadioSample* data;
    unsigned n,head,capacity;
    int line;
    uint32_t maxAge;
    const RadioSample& event(unsigned i)const{return data[(head+i)%capacity];}
};
struct RadioNoise {
    float power=1,seconds=22,screening=.12f,memory=1800;
    float portalM=45,surveySeconds=5;
    float threshold=2.7f,slope=.88f,goodFraction=.40f,glDiscount=.55f;
    float estimated=.6f,contrast=.90f;
    // Effective independent surveys in the open-sky prior, decay in
    // seconds and confidence exponent for uncertain surface locations.
    float priorLooks=2,learnSeconds=1800,openPower=2,blankMix=1;
    float strength(int seen,int good,int gl)const{
        return ((1-goodFraction)*seen+goodFraction*good)*(1-glDiscount*gl/std::max(1,seen));
    }
    float signal(int seen,int good,int gl,int quality)const{
        float score=threshold-slope*strength(seen,good,gl)-(quality==6?estimated:0.f);
        return contrast*tanhf(.5f*score);
    }
};
// One open-track rate per receiver and leg. The short-term screened
// state in PortalFactor still belongs to each individual trajectory.
struct SurfaceReception {
    float looks=0,signals=0;
    uint32_t at=0;
    float observe(uint32_t now,float open,int seen,int good,int gl,int quality,const RadioNoise& m){
        float x=m.strength(seen,good,gl);
        if(!(m.priorLooks>0 && m.learnSeconds>0 && m.slope>0 && m.threshold>0))
            return m.signal(seen,good,gl,quality);
        float seconds=(now-at)*.001f;
        float keep=expf(-seconds/m.learnSeconds);
        looks*=keep;signals*=keep;
        float score=m.threshold-m.slope*x,sensitivity=1;
        if(looks>0){
            // Gamma-Poisson predictive ratio, bore rate b times the open
            // rate. Choose b and the prior shape to recover the original
            // intercept and slope exactly on a new train.
            float r=m.priorLooks,b=r/((r+1)*expf(m.slope)-1);
            auto scale=[&](float rate){return log1pf((1-b)/(rate+b));};
            float shape=m.threshold/scale(r)+signals;
            score=(shape+x)*scale(r+looks)+x*logf(b);
            // A receiver that usually hears nothing even on the surface
            // also has little power to distinguish an isolated signal from
            // background. Mix with a neutral response using the predictive
            // probability of another empty survey, before seeing this one.
            float blank=expf(-shape*log1pf(1/(r+looks)));
            sensitivity-=m.blankMix*looks/(r+looks)*blank;
        }
        // Freeze this report's likelihood before learning from it. Use
        // the prior open mass once, regardless of the number of paths.
        float independent=looks>0?-expm1f(-seconds/m.seconds):1;
        float w=open>0?independent*powf(std::min(open,1.f),m.openPower):0;
        looks+=w;signals+=w*x;at=now;
        return sensitivity*m.contrast*tanhf(.5f*(score-(quality==6?m.estimated:0.f)));
    }
};
class RailRadio {
    static constexpr unsigned Limit=48*rail_limits::history;
    RadioSample data[Limit]{};
    unsigned head=0,n=0;
    int route=-1;
    bool live=false;
    SurfaceReception baseline;
public:
    void clear(){route=-1;n=head=0;live=false;baseline={};}
    const SurfaceReception& surface()const{return baseline;}
    int line()const{return route;}
    unsigned count()const{return n;}
    RadioSeries recent()const{return {data,n,head,Limit,route,300000};}
    const RadioSample& event(unsigned i)const{return recent().event(i);}
    const RadioSample& latest()const{return event(n-1);}
    bool available(uint32_t now)const{return live && now-latest().at<=6500;}
    void interrupt(){live=false;}
    bool sample(uint32_t now,int line,unsigned groups,int listed,int seen,int good,int quality,int gl=0,
                RadioNoise tuning={},float open=0){
        if(route!=line){clear();route=line;}
        if((n && int32_t(now-latest().at)<4000) ||
           (baseline.looks>0 && int32_t(now-baseline.at)<=0))return false;
        while(n && now-event(0).at>=300000){head=(head+1)%Limit;--n;}
        // Missing UART traffic gives no information about reception.
        if(!groups || good<0 || good>seen || seen>listed || gl<0 || gl>seen ||
           quality<0 || quality>6){interrupt();return false;}
        float contrast=baseline.observe(now,open,seen,good,gl,quality,tuning);
        // A sky survey alongside a position solution can teach us about
        // reception, but the position already supplies the location update.
        if(quality!=0 && quality!=6){interrupt();return false;}
        // Power likelihood for correlated reports from the same carriage.
        // A gap supplies time for decorrelation but no invented samples.
        float weight=tuning.power*(n?-expm1f(-float(now-latest().at)/(1000*tuning.seconds)):1);
        if(n==Limit){head=(head+1)%Limit;--n;}
        data[(head+n++)%Limit]={now,contrast,weight,tuning.screening,tuning.memory,tuning.portalM,tuning.surveySeconds};
        live=true;return true;
    }
};
}
