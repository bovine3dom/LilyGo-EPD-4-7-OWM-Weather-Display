// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "assist_map.h"
#include "card_passage.h"

namespace badge::phone {
// Price the *change* in usefulness of the same 15 s search. Use a small
// quadrature of the resident clocks, including both departure phases.
// The full posterior remains at now. Only the scheduler sees this sketch.
struct Outlook {
    float bore=0,split=0,release=0;
};
struct Opportunity:Outlook {
    struct Point {field::V xy;float weight;unsigned route;bool platform;};
    static constexpr unsigned Samples=3,Limit=Samples*2*card::CardPassage::Limit;
    Point samples[Limit];
    unsigned n=0;
    void add(Point p,float cover,float east,float sigma){
        bore+=p.weight*cover;
        for(unsigned j=0;j<n;++j){
            auto& q=samples[j];
            bool branch=p.route!=q.route;
            if(!branch && p.platform==q.platform)continue;
            float dx=(p.xy.x-q.xy.x)*east,dy=p.xy.y-q.xy.y;
            // Gaussian overlap. Co-located services stay indistinguishable.
            float contrast=-expm1f(-(dx*dx+dy*dy)/(8*sigma*sigma));
            (branch?split:release)+=2*p.weight*q.weight*contrast;
        }
        samples[n++]=p;
    }
    bool project(const card::CardPassage& path,const MapEstimate& e,uint32_t now,uint32_t lead,float sigma){
        auto& d=*e.density();
        float east=eastScale(e.pose.p);
        for(unsigned j=0;j<d.n;++j){
            if(e.axes.plane(j) || e.axes.local(j))continue;
            unsigned i=e.axes.origin[j].id;
            if(i>=path.branches() || n+Samples>Limit)return false;
            auto& b=path.branch(i);auto& p=d.paths[j];
            float w=p.mass/(d.total*Samples);
            bool ok=b.fusion.preview<Samples>(b.tt,b.trip,b.anchor,now,lead,p.alternate,[&](auto f){
                auto xy=e.axes.at(j,f.chain).p;
                auto sky=ridebook::PortalFactor::exposure(b.profile.portals(),0,f.chain,f.chain,
                                                          hypotf(sigma,4*f.speed));
                add({xy,w,i,f.platform},sky.cover,east,sigma);
            });
            if(!ok)return false;
        }
        return n>0;
    }
};
// Prices are expected score equivalents in metres. A minute spent waiting
// costs part of the current risk even if the later measurement succeeds.
struct SearchWindow {
    float splitM=300,releaseM=155,delayM=100,periodS=600,portal=1;
    uint32_t leadMs=10000;
    float gain(const Outlook& a,const Outlook& b,const Decision& d,float seconds)const{
        float immediate=std::max(0.f,d.gps)+d.opportunity;
        auto event=[&](const Outlook& x){return (1-x.bore)*(splitM*x.split+releaseM*x.release);};
        float cost=(d.risk+delayM)*seconds/periodS+d.surprise*400;
        return portal*immediate*(a.bore-b.bore)+event(b)-event(a)-cost;
    }
    // Only separation can move a live request. Compare the other two
    // prices on the same samples and record their preferred delays.
    static SearchWindow field(){
        SearchWindow w;w.releaseM=0;w.portal=0;return w;
    }
    struct Offer {
        uint32_t wait=0;float saving=0;
        bool reviewed=false;
        uint8_t departure=0,exit=0;
    };
    Offer best(const card::CardPassage& path,const MapEstimate& e,const Decision& d,
               uint32_t now,float sigma)const{
        // Preview reads only resident chords and the current posterior.
        // Each task owns its point buffer. Compare prices in time order
        // after the join so exact ties always keep the earlier offer.
        Outlook view[5];
        bool ok[5]{};
        card::ClockBatch::apply(path.dispatch,5,[&](unsigned i){
            Opportunity o;
            ok[i]=o.project(path,e,now,leadMs+30000*i,sigma);
            view[i]=o;
        });
        if(!ok[0])return {};
        auto& a=view[0];
        Offer best;best.reviewed=true;
        SearchWindow station,exit;
        station.splitM=station.portal=0;exit.splitM=exit.releaseM=0;
        float phaseGain=0,skyGain=0;
        for(unsigned i=1;i<5;++i){
            if(!ok[i])continue;
            unsigned seconds=30*i;
            auto& b=view[i];
            float v=gain(a,b,d,seconds);
            if(v>best.saving){best.wait=seconds*1000;best.saving=v;}
            float phase=station.gain(a,b,d,seconds),sky=exit.gain(a,b,d,seconds);
            if(phase>phaseGain){best.departure=seconds;phaseGain=phase;}
            if(sky>skyGain){best.exit=seconds;skyGain=sky;}
        }
        return best;
    }
    // Reserve at most one absolute window per affordable opportunity.
    // Re-check the ordinary decision and any new evidence on every tick.
    uint32_t deadline=0,generation=0,fix=0;
    bool pending=false;
    float surprise=0;
    template<class Price> Offer review(const Decision& d,uint32_t now,uint32_t stamp,unsigned version,
                                        bool eligible,Price price){
        if(pending){
            if(!eligible || stamp!=fix || version!=generation || d.surprise>surprise || int32_t(deadline-now)<=0){
                pending=false;return {};
            }
            return {deadline-now,0};
        }
        if(!eligible || d.action!=Decision::Search)return {};
        auto offer=price();
        if(offer.wait){
            deadline=now+offer.wait;fix=stamp;generation=version;pending=true;surprise=d.surprise;
        }
        return offer;
    }
    Offer plan(Decision& d,const Requests& r,const card::CardPassage* path,const MapEstimate& e,
               uint32_t now,uint32_t age,bool retry){
        bool eligible=!retry && !d.gpsWait && path && e.visible() && e.axes.graph==path &&
                      e.train.point.ok && !e.train.pastEnd;
        auto offer=review(d,now,now-age,path?path->generation():0,eligible,
            [&]{return best(*path,e,d,now,r.model.gpsSigma);});
        if(offer.wait && d.action==Decision::Search){
            d.opportunity+=offer.saving;
            // Preserve a useful cheap check when there is time for it.
            d.action=!d.cheapWait && d.cheap>0 && offer.wait*.001f>r.model.checkLeadS?
                     Decision::Check:Decision::Wait;
        }
        return offer;
    }
};
}
