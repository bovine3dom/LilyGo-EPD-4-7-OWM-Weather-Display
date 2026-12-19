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
    } rows[6][8][7];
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
        for(unsigned j=0;j<Rows;++j){
            if(offset(j)>offset(j+1) || offset(j+1)>bytes-Start)return false;
            auto c=slice(j);int previous=INT32_MIN;
            while(c.p<c.end){
                if(c.end-c.p<3 || (c.p[2]==255 && c.end-c.p<7) || c.tick()<=previous)return false;
                previous=c.tick();if(!c.take())return false;
            }
        }
        if(!offset(1))return false;
        for(unsigned d=0;d<6;++d)for(unsigned l=0;l<8;++l)for(unsigned r=0;r<7;++r){
            Cursor level[]={slice(0),slice(1+d),slice(7+d*8+l),slice(55+(d*8+l)*7+r)};
            // Pool exactly as in darwin_progress.py. Each parent supplies
            // 'shrink' observations. An empty row inherits all its mass.
            double left=1;
            for(int i=3;i>=0;--i){
                double total=i?shrink:0;
                for(auto it=level[i];it.p!=it.end;)total+=it.take();
                level[i].unit=left/total;left=shrink*level[i].unit;
            }
            double cdf=0;int knot=MotionLaw::Cells;
            while(knot>=0){
                int tick=INT32_MAX;
                for(auto& c:level)tick=std::min(tick,c.tick());
                if(tick==INT32_MAX)return false;
                double mass=0;
                for(auto& c:level)if(c.tick()==tick)mass+=c.unit*c.take();
                // A reported actual has minute precision. Spread ties over
                // that minute. A working pass clock can have a half minute.
                while(knot>=0){
                    float edge=.5f*MotionLaw::normal(1);
                    double p=std::clamp(1-MotionLaw::normal(knot),edge,1-edge);
                    if(p>cdf+mass)break;
                    rows[d][l][r].seconds[knot--]=float(30*tick+60*((p-cdf)/mass-.5));
                }
                cdf+=mass;
            }
        }
        loaded=true;return true;
    }
    // Interpolate neighbouring minute reports for a continuous delay estimate.
    // The rank stays fixed when later evidence changes a motion cell's mass.
    float change(float seconds,float late,float recent,float z)const{
        int i=0;while(i+1<MotionLaw::Cells && z>MotionLaw::z(i+1))++i;
        float f=std::clamp((z-MotionLaw::z(i))/(MotionLaw::z(i+1)-MotionLaw::z(i)),0.f,1.f);
        auto& table=rows[duration(seconds)];
        auto at=[&](unsigned j){
            auto pick=[&](unsigned k){return table[j][k].sample(i,f);};
            if(!std::isfinite(recent))return pick(6);
            float m=recent/60,lo=floorf(m),a=pick(trend(lo));
            return a+(m-lo)*(pick(trend(lo+1))-a);
        };
        float m=late/60,lo=floorf(m),a=at(delay(lo));
        return a+(m-lo)*(at(delay(lo+1))-a);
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
    float resolutionS=60,extrapolateS=3600;
    float rate(float base,float run,float late,float recent,float z)const{
        if(!(weight>0 && run>0 && base>0) || !arrival || !arrival->ready() || !std::isfinite(late))return base;
        auto pace=[&](const DarwinTable& table,float span){
            float delta=table.change(span,late,history?recent:NAN,z);
            return std::max(0.f,1+delta/span);
        };
        float value=pace(*arrival,run);
        if(pass && pass->ready() && passShare>0)
            value+=std::min(1.f,passShare)*(pace(*pass,.5f*run)-value);
        // Short runs are close to the archive's time resolution. Long
        // runs outside the training support gradually return to the field law.
        float w=std::min(1.f,weight)*run/(run+resolutionS);
        float beyond=std::max(0.f,run-3600)/extrapolateS;
        w/=1+beyond*beyond;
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
        float recent=before>=0 && q.dep(from)-q.dep(before)<=3600?late-old:NAN;
        previous=late;last=int(from);
        return prior->rate(base,float(q.publishedArr(to)-q.dep(from)),late,recent,z);
    }
};
}
