// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstring>
#include "run_plan.hpp"
#include "rail_kinematics.hpp"

namespace ridebook {
// DP01 holds counts, not a bespoke curve for one line. Decode once, outside
// the forecast loop. Each row is an inverse CDF on the motion bank's knots.
class DarwinTable {
    static constexpr unsigned Rows=391,Start=8+4*(Rows+1);
    struct Cursor {
        const uint8_t* p;
        const uint8_t* end;
        double unit=0;
        int tick()const{return p==end?INT32_MAX:int16_t(u16(p));}
        uint32_t take(){
            uint32_t n=p[2];p+=3;
            if(n==255){n=u32(p);p+=4;}
            return n;
        }
    };
    struct Row {
        float seconds[MotionLaw::Cells+1];
        float sample(int i,float f)const{return seconds[i]+f*(seconds[i+1]-seconds[i]);}
    } rows[Rows];
    static constexpr unsigned Duration=1,Delay=7,Trend=55;
    bool loaded=false;
    static unsigned duration(float s){return (s>=180)+(s>=300)+(s>=600)+(s>=900)+(s>=1800);}
    static unsigned delay(float m){return (m>=0)+(m>=1)+(m>=3)+(m>=5)+(m>=10)+(m>=15)+(m>=30);}
    static unsigned trend(float m){return (m>=-1)+(m>=0)+(m>=1)+(m>=2)+(m>=5);}
public:
    enum Event {Arrival,Pass};
    bool ready()const{return loaded;}
    bool load(const uint8_t* data,size_t bytes,Event event,float shrink=200){
        loaded=false;
        if(!data || bytes<Start || std::memcmp(data,"DP01",4) || u16(data+4)!=event || u16(data+6)!=1 ||
           !(shrink>0 && std::isfinite(shrink)))return false;
        auto offset=[&](unsigned i){return u32(data+8+4*i);};
        if(offset(0) || offset(Rows)!=bytes-Start)return false;
        auto slice=[&](unsigned i){return Cursor{data+Start+offset(i),data+Start+offset(i+1)};};
        float tickWidth=event==Pass?30:60;
        for(unsigned j=0;j<Rows;++j){
            if(offset(j)>offset(j+1) || offset(j+1)>bytes-Start)return false;
            auto c=slice(j);int previous=INT32_MIN;
            while(c.p<c.end){
                if(c.end-c.p<3 || (c.p[2]==255 && c.end-c.p<7) || c.tick()<=previous)return false;
                previous=c.tick();if(previous%2)tickWidth=30;
                if(!c.take())return false;
            }
        }
        if(!offset(1))return false;
        for(unsigned row=1;row<Rows;++row){
            // Evaluate each parent too. A missing observation on the
            // badge differs from a missing report in the training archive.
            Cursor level[]={slice(0),slice(0),slice(0),slice(0)};
            int last=row>=Trend?3:row>=Delay?2:1;
            unsigned j=row;
            for(int i=last;i>0;--i){
                level[i]=slice(j);
                if(i==3)j=Delay+(j-Trend)/7;
                if(i==2)j=Duration+(j-Delay)/8;
            }
            // Pool exactly as in darwin_progress.py. Each parent supplies
            // 'shrink' observations. An empty row inherits all its mass.
            double left=1;
            for(int i=last;i>=0;--i){
                double total=i?shrink:0;
                for(auto it=level[i];it.p!=it.end;)total+=it.take();
                level[i].unit=left/total;left=shrink*level[i].unit;
            }
            double cdf=0;int knot=MotionLaw::Cells;
            while(knot>=0){
                int tick=INT32_MAX;
                for(int i=0;i<=last;++i)tick=std::min(tick,level[i].tick());
                if(tick==INT32_MAX)return false;
                double mass=0;
                for(int i=0;i<=last;++i)if(level[i].tick()==tick)mass+=level[i].unit*level[i].take();
                // Spread ties over one reporting bin. Adjacent half-minute
                // pass bins must meet in order at their shared boundary.
                while(knot>=0){
                    float edge=.5f*MotionLaw::normal(1);
                    double p=std::clamp(1-MotionLaw::normal(knot),edge,1-edge);
                    if(p>cdf+mass)break;
                    rows[row].seconds[knot--]=float(30*tick+tickWidth*((p-cdf)/mass-.5));
                }
                cdf+=mass;
            }
        }
        loaded=true;return true;
    }
    // Interpolate neighbouring minute reports for a continuous delay estimate.
    // The rank stays fixed when later evidence changes a motion cell's mass.
    float change(float seconds,float late,float recent,float z,bool history=true)const{
        int i=0;while(i+1<MotionLaw::Cells && z>MotionLaw::z(i+1))++i;
        float f=std::clamp((z-MotionLaw::z(i))/(MotionLaw::z(i+1)-MotionLaw::z(i)),0.f,1.f);
        unsigned d=duration(seconds);
        if(!std::isfinite(late))return rows[Duration+d].sample(i,f);
        auto at=[&](unsigned j){
            unsigned pair=d*8+j;
            if(!history)return rows[Delay+pair].sample(i,f);
            auto pick=[&](unsigned k){return rows[Trend+pair*7+k].sample(i,f);};
            if(!std::isfinite(recent))return pick(6);
            float m=recent/60,lo=floorf(m),a=pick(trend(lo));
            return a+(m-lo)*(pick(trend(lo+1))-a);
        };
        float m=late/60,lo=floorf(m),a=at(delay(lo));
        return a+(m-lo)*(at(delay(lo+1))-a);
    }
};

// Spend part of a predicted time loss at a restriction. Integrate the
// clock derivative (symmetric ramps and an optional stand) exactly.
// The spatial profile keeps its speed limits and braking curve. The
// slope bounds the extra acceleration by slope * peak speed.
struct RunningRestriction {
    float start=0,ramp=0,hold=0,depth=0;
    bool fit(float normal,float lost,float peak,float acceleration,float percentile){
        if(!(normal>0 && lost>0 && peak>0 && acceleration>0) ||
           !std::isfinite(normal+lost+peak+acceleration))return false;
        float scale=peak/acceleration;
        ramp=std::min(scale,sqrtf(lost*scale));
        depth=ramp/scale;
        hold=std::max(0.f,lost-scale);
        auto free=normal+lost-2*ramp-hold;
        if(free<0)return false; // The distributed restriction fits this short leg.
        start=std::clamp(percentile,0.f,1.f)*free;
        return true;
    }
    struct Sample {float progress,rate;};
    Sample at(float t)const{
        auto x=t-start;
        if(x<=0)return {t,1};
        if(x<ramp){
            float d=depth*(x/ramp);
            return {t-.5f*d*x,1-d};
        }
        float lost=ramp*depth+hold;
        if(x<ramp+hold)return {start+.5f*ramp,0};
        // Subtract the hold boundary first. This keeps the first recovery
        // sample at or below ramp even after a long, rounded stand.
        float left=ramp-(x-(ramp+hold));
        if(left>0){
            float d=depth*(left/ramp);
            return {t-lost+.5f*d*left,1-d};
        }
        return {t-lost,1};
    }
};

// The pass and arrival are correlated views of a single running clock.
// Blend their time-per-distance quantiles with the existing process law.
// There is no extra observation and no second dwell or traffic allowance.
struct DarwinPrior {
    const DarwinTable* arrival=nullptr;
    const DarwinTable* pass=nullptr;
    float weight=0,passShare=.35f;
    bool history=true;
    enum Effect {Blend,Relative,Increment} effect=Blend;
    float resolutionS=60,extrapolateS=3600;
    float restrictionMps2=0; // Optional in-leg timing experiment.
    float rate(float base,float run,float late,float recent,float z,bool missing=false)const{
        if(!(weight>0 && run>0 && base>0) || !arrival || !arrival->ready() || !std::isfinite(late))return base;
        auto pace=[&](const DarwinTable& table,float span){
            float delta=table.change(span,late,recent,z,history && !missing);
            if(effect==Blend)return std::max(0.f,1+delta/span);
            // Correct the field clock at the same percentile. Subtract
            // normal running variation to isolate disruption and recovery.
            float reference=effect==Relative?table.change(span,NAN,NAN,z):0;
            return asinhf((delta-reference)/span);
        };
        float value=pace(*arrival,run);
        if(pass && pass->ready() && passShare>0)
            value+=std::min(1.f,passShare)*(pace(*pass,.5f*run)-value);
        // Short runs are close to the archive's time resolution. Long
        // runs outside the training support gradually return to the field law.
        float w=std::min(1.f,weight)*run/(run+resolutionS);
        float beyond=std::max(0.f,run-3600)/extrapolateS;
        w/=1+beyond*beyond;
        if(effect!=Blend)return base*expf(-w*value);
        float blended=(1-w)/base+w*value;
        return blended>0?1/blended:base;
    }
};

// This cursor lives for one projected trajectory. Predicted departures
// condition its next transition only. They never enter the ride journal.
struct RunProgress {
    const DarwinPrior* prior=nullptr;
    const Evidence* reports=nullptr;
    float z=0,previous=NAN;
    int last=-1;
    float rate(const RunPlan& q,unsigned i,uint32_t measured,float base,float late,bool launched){
        if(!prior || !(prior->weight>0))return base;
        unsigned from=i,to=i+1;
        while(from && (q.flags(from)&2))--from;
        while(to<q.n && (q.flags(to)&2))++to;
        if(to>=q.n || (q.flags(from)&2))return base;
        int before=int(from)-1;
        while(before>=0 && (q.flags(before)&2))--before;
        auto observed=[&](int call){
            if(reports && call>=0)for(unsigned j=reports->n;j;--j){
                auto& e=reports->items[j-1];
                if(e.departure && e.utc<=measured && q.eventCall(e)==call)
                    return float(int64_t(e.utc)-q.dep(call));
            }
            return float(NAN);
        };
        if(!launched){
            float actual=observed(int(from));
            if(std::isfinite(actual))late=actual;
        }
        float old=before==last?previous:observed(before);
        bool comparable=before>=0 && q.dep(from)-q.dep(before)<=3600;
        float recent=comparable?late-old:NAN;
        previous=late;last=int(from);
        bool missing=comparable && !std::isfinite(old);
        return prior->rate(base,float(q.publishedArr(to)-q.dep(from)),late,recent,z,missing);
    }
};
}
