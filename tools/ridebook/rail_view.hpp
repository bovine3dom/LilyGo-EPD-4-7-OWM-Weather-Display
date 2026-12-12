// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_fusion.hpp"

namespace ridebook {
// Freeze a receiver observation against the actual cells of the map, before
// any asynchronous terrain reads. Each byte identifies a mapped environment
// or a surface site. The motion index always increases in travel order.
class RailView {
    enum {Unknown,Surface,Bore,FirstSite};
    struct Run {
        RunKey key;
        float weight,alt;
        uint8_t place[2][MotionLaw::Cells];
    } runs[CoastKeys::Limit];
    unsigned n=0;
    uint32_t at=0,fix=0,tick=0,revision=0;
    int line=-1;
    SkyState light=SkyState::Unavailable;
    float centre=0,bore=1;
    uint8_t site(float s){
        for(unsigned j=0;j<count;++j)if(fabsf(chain[j]-s)<60)return FirstSite+j;
        if(count==Sites)return Surface;
        chain[count]=s;vote[count]=0;
        return FirstSite+count++;
    }
public:
    static constexpr unsigned Sites=32;
    unsigned count=0;
    float chain[Sites];
    int8_t vote[Sites]; // one bounded, correlated panel of directions
    bool comparesBore()const{return bore!=1;}
    bool blackout()const{return bore>1;}
    bool freeze(const RailFusion& bank,const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,
                uint32_t now,const RailRadio& rf,const RailPortals& map,bool bearings){
        count=n=0;bore=1;line=rf.line();light=rf.sky(now);
        if(light==SkyState::Unavailable || !map.count(line))return false;
        auto a=measuredAnchor(tt,ride,live,now);
        if(a.fix.utc && now-a.at<12000)return false;
        auto d=bank.current(tt,ride,a,now);
        if(!d || !d->n || d->partial || !(d->total>0))return false;
        at=now;fix=a.fix.utc;tick=a.at;revision=ride.revision;centre=d->median();
        auto& joint=ride.joint;
        auto past=joint.n && joint.fix==fix?joint.views:ViewHistory{};
        bool sample=bearings && light!=SkyState::Dark && past.distinct(now,centre);
        bool in=false,out=false;
        for(unsigned k=0;k<d->n;++k){
            auto& p=d->paths[k];
            unsigned j=0;while(j<n && !sameRun(runs[j].key,p.key))++j;
            if(j==n){auto& r=runs[n++];r={};r.key=p.key;}
            auto& r=runs[j];r.weight+=p.mass;if(p.alternate)r.alt=p.mass;
            for(int i=0;i<MotionLaw::Cells;++i){
                // Assign a class only when the entire cell is safely inside
                // the same interval. Keep uncertain portal geometry neutral.
                float lo=p.x[i],hi=p.x[i+1],s=.5f*(lo+hi);
                auto span=map.at(line,s);
                if(lo-span.lo<150 || span.hi-hi<150 || !(p.law.mass(i)>0))continue;
                auto& place=r.place[p.alternate][p.reverse?MotionLaw::Cells-1-i:i];
                if(span.kind==RailPortals::Bore){in=true;place=Bore;}
                if(span.kind==RailPortals::Open){
                    out=true;place=Surface;
                    // Sample the most probable paths first. Each horizon
                    // represents only a short cell around its own site.
                    if(sample && hi-lo<=400 && p.mass*p.law.mass(i)>=.0005f*d->total)place=site(s);
                }
            }
        }
        // A whole panel and the evidence for being outside a tunnel give
        // one likelihood per cell. A paired fade always takes precedence.
        if(in && out){
            if(light==SkyState::Strong && !past.lit)bore=.25f;
            if(light==SkyState::Dark && !past.dark)bore=2;
        }
        if(count<2)count=0;
        return bore!=1 || count;
    }
    bool apply(const Timetable& tt,RideSession& ride,const TunnelAnchor& live,uint32_t now,const RailRadio& rf){
        if(!n || revision!=ride.revision || now-at>4500 || line!=rf.line() || light!=rf.sky(now))return false;
        auto a=measuredAnchor(tt,ride,live,now);
        if(fix!=a.fix.utc || tick!=a.at)return false;
        bool contrast=false;
        for(unsigned i=0;i<count;++i)contrast|=vote[i]!=0;
        if(!contrast && bore==1)return false;
        auto& joint=ride.joint;
        if(joint.fix!=fix)joint.n=0;
        joint.fix=fix;joint.at=at;
        for(unsigned j=0;j<n;++j){
            auto& r=runs[j];
            auto x=joint.get(r.key,r.alt/r.weight);
            if(!x)continue;
            auto& state=x->completed;
            bool changed=false;
            state.condition([&](unsigned alt){
                float likelihood[MotionLaw::Cells];
                for(int i=0;i<MotionLaw::Cells;++i){
                    unsigned id=r.place[alt][i];
                    int v=id>=FirstSite && id-FirstSite<count?vote[id-FirstSite]:0;
                    likelihood[i]=id==Bore?bore:v>0?1.25f:v<0?.8f:1.f;
                    changed|=likelihood[i]!=1;
                }
                return state.law[alt].condition(likelihood);
            });
            if(changed)++state.views;
            static_cast<PhasePosterior&>(*x)=state;
        }
        auto& past=joint.views;
        if(contrast){past.at=at;past.chain=centre;++past.panels;}
        if(bore<1)past.lit=true;
        if(bore>1)past.dark=true;
        ++ride.revision;
        return true;
    }
};
}
