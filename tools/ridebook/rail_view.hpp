// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_fusion.hpp"

namespace ridebook {
// Freeze a receiver observation against the actual cells of the map, before
// any asynchronous terrain reads. The motion index increases in travel order.
class RailView {
    struct Site {uint8_t id,surface;};
    struct Run {
        RunKey key;
        float weight,alt;
        Site place[2][MotionLaw::Cells];
    } runs[CoastKeys::Limit];
    unsigned n=0,minimum=2;
    uint32_t at=0,fix=0,tick=0,revision=0;
    int line=-1;
    float centre=0,weight=0;
    uint8_t site(float s){
        for(unsigned j=0;j<count;++j)if(fabsf(chain[j]-s)<60)return j+1;
        if(count==Sites)return 0;
        chain[count]=s;vote[count]=0;
        return ++count;
    }
public:
    static constexpr unsigned Sites=32;
    unsigned count=0;
    float chain[Sites];
    float vote[Sites]; // directional contrasts, conditional on receiving signals
    // Store the surface likelihood at each surveyed site. A finer grid
    // can use the same observations without reading terrain from SD.
    struct Field {
        unsigned n=0;
        float chain[Sites],contrast[Sites];
        float response(float s,const ViewNoise& noise)const{
            float distance=INFINITY,value=0;
            for(unsigned i=0;i<n;++i){
                float d=fabsf(s-chain[i]);
                if(d<60)return contrast[i]; // same coalesced site as freeze()
                if(d<distance){distance=d;value=contrast[i];}
            }
            // Outside the sampled sites the directional constraint
            // decays towards unit likelihood over the resolution scale.
            return value*noise.resolution(2*std::max(0.f,distance-60));
        }
    };
    void save(Field& f)const{
        f.n=count;
        for(unsigned i=0;i<count;++i){
            f.chain[i]=chain[i];f.contrast[i]=expm1f(weight*tanhf(vote[i]));
        }
    }
    bool freeze(const RailFusion& bank,const Timetable& tt,const RideSession& ride,const TunnelAnchor& live,
                uint32_t now,const RailRadio& rf,const RailPortals& map,bool bearings,bool shared=false){
        count=n=0;line=rf.line();minimum=shared?1:2;
        if(!bearings || !rf.available(now) || !map.count(line))return false;
        auto a=measuredAnchor(tt,ride,live,now);
        if(a.fix.utc && now-a.at<12000)return false;
        auto d=bank.current(tt,ride,a,now);
        if(!d || !d->n || d->partial || !(d->total>0))return false;
        at=now;fix=a.fix.utc;tick=a.at;revision=ride.revision;centre=d->median();
        auto& joint=ride.joint;
        auto past=joint.n && joint.fix==fix?joint.views:ViewHistory{};
        auto noise=bank.tuning().view;
        weight=noise.power*past.weight(now,centre,noise);
        if(!(weight>0))return false;
        for(unsigned k=0;k<d->n;++k){
            auto& p=d->paths[k];
            unsigned j=0;while(j<n && !sameRun(runs[j].key,p.key))++j;
            if(j==n){auto& r=runs[n++];r={};r.key=p.key;}
            auto& r=runs[j];r.weight+=p.mass;if(p.alternate)r.alt=p.mass;
            for(int i=0;i<MotionLaw::Cells;++i){
                float lo=p.x[i],hi=p.x[i+1];
                // Limit terrain reads to local cells with appreciable mass.
                // Taper directional evidence with the exposed part of a cell.
                if(p.mass*p.law.mass(i)<.0005f*d->total)continue;
                auto sky=PortalFactor::exposure(map,line,lo,hi,noise.portalM).surface*noise.resolution(hi-lo);
                if(sky>0){
                    auto& place=r.place[p.alternate][p.reverse?MotionLaw::Cells-1-i:i];
                    place={site(.5f*(lo+hi)),uint8_t(lroundf(255*sky))};
                }
            }
        }
        return count>=minimum;
    }
    bool apply(const Timetable& tt,RideSession& ride,const TunnelAnchor& live,uint32_t now,const RailRadio& rf){
        if(!n || count<minimum || revision!=ride.revision || now-at>4500 || line!=rf.line() || !rf.available(at))return false;
        auto a=measuredAnchor(tt,ride,live,now);
        if(fix!=a.fix.utc || tick!=a.at)return false;
        bool contrast=false;
        for(unsigned i=0;i<count;++i)contrast|=vote[i]!=0;
        if(!contrast)return false;
        auto& joint=ride.joint;
        if(joint.fix!=fix)joint.n=0;
        joint.fix=fix;joint.at=at;
        for(unsigned j=0;j<n;++j){
            auto& r=runs[j];
            auto x=joint.get(r.key,r.alt/r.weight);
            if(!x)continue;
            auto& state=*x;
            bool changed=false;
            PhaseLikelihood observation;
            for(unsigned alt=0;alt<2;++alt)if(state.possible(alt)){
                auto& likelihood=observation.phase[alt];
                for(int i=0;i<MotionLaw::Cells;++i){
                    auto site=r.place[alt][i];
                    float v=site.id?vote[site.id-1]:0;
                    // Bound the entire panel as one correlated observation.
                    likelihood[i]=1+(site.surface/255.f)*expm1f(weight*tanhf(v));
                    changed|=likelihood[i]!=1;
                }
            }
            state.conditionAt(observation,at);
            if(changed)++state.views;
        }
        auto& past=joint.views;
        past.at=at;past.chain=centre;++past.panels;
        ++ride.revision;
        return true;
    }
};
}
