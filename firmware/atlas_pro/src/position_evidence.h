// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "trip_screens.h"
#include "band_profile.h"
#include "../../../tools/ridebook/rail_fusion.hpp"
#include <cstdarg>

namespace badge {
struct PositionEvidence {
    ridebook::PositionDensity density;
    ridebook::RailEstimate estimate;
    ridebook::TunnelAnchor anchor;
    BandProfiles profiles;
    struct Axis {
        float zero=0;
        int dir=1;
        float left=NAN;
        float offset(float chain)const{return (chain-zero)*dir;}
    } axis[MapAxes::Slots];
    unsigned area=MapAxes::Slots;bool onFoot=false;
    int dir=1;
    float centre=-1;
    bool clockOnly=false;
    const char* source="";char hint[60]{};
    // Read the bank only when this frame used it. A track change or a new selection
    // can otherwise expose the previous railway's cached distances.
    void read(const ridebook::Timetable& tt,const ridebook::RideSession& trip,const ridebook::RailFusion& bank,
              const ridebook::TunnelAnchor& live,uint32_t now,const ridebook::RailEstimate& e,
              const char* origin,float marker,bool queried,bool planOnly,
              const ridebook::PositionDensity* reported=nullptr,const MapAxes* axes=nullptr){
        estimate=e;source=origin;hint[0]=0;clockOnly=planOnly;centre=marker;anchor={};
        auto& d=density;auto& p=e.point;
        if(queried && !(axes && axes->local(0)))anchor=ridebook::measuredAnchor(tt,trip,live,now);
        if(reported){if(reported!=&d)d=*reported;}
        else if(queried && p.ok && p.chain==marker)bank.describe(tt,trip,anchor,now,d);
        else d.clear();
        profiles=BandProfiles(d,axes);
        area=axes?axes->area:MapAxes::Slots;onFoot=axes && axes->onFoot;
        dir=p.dir?p.dir:anchor.fix.dir?anchor.fix.dir:1;
        if(!d.n)return;
        if(axes && axes->trace && (!p.ok || axes->localEnd || area<d.n)){
            // Each graph branch measures displacement from its own prediction.
            // Put zero under the marker. Project the branch's origin onto
            // the marker heading, then measure travel along that railway.
            centre=p.ok?marker:std::isfinite(axes->graphCentre)?axes->graphCentre:d.paths[0].chain;dir=1;
            auto main=axes->at(0,centre);
            if(onFoot)main.p=axes->station;
            for(unsigned k=0;k<profiles.count;++k){
                unsigned j=profiles.first[k];
                // The rail origin can be hundreds of kilometres away.
                // Keep the passage's local coordinate for a dated branch.
                if(p.ok && !axes->localEnd && !axes->plane(j)){
                    axis[k]={k && std::isfinite(axes->otherCentre)?axes->otherCentre:centre,dir};
                    continue;
                }
                float at=k==0?centre:d.paths[j].chain;
                auto pose=axes->at(j,at);
                int sign=axes->plane(j)?1:field::dot(main.d,pose.d)<0?-1:1;
                auto delta=pose.p-main.p;
                axis[k]={at-sign*field::dot(delta,main.d),sign,main.d.x*delta.y-main.d.y*delta.x};
            }
        }else{
            // The marker is the conditional median on the preferred route.
            centre=axes && axes->trace?marker:d.median();
            axis[0]={centre,dir};
            for(unsigned k=1;k<profiles.count;++k)
                axis[k]={std::isfinite(axes->otherCentre)?axes->otherCentre:centre,dir};
        }
    }
    float span()const{
        float extent=10;
        for(unsigned j=0;j<density.n;++j){
            auto& p=density.paths[j];float x=axis[profiles.lane(j)].zero;
            extent=std::max({extent,p.high-x,x-p.low});
        }
        return ceilf(extent);
    }
    float column(unsigned k,int i,float width)const{
        auto a=axis[k];int j=a.dir*i;
        return profiles.mass(density,k,a.zero+(j-.5f)*width,a.zero+(j+.5f)*width);
    }
};
template<class C> struct EvidenceInk {
    C& c;
    void line(int y,int h,const char* fmt,...){
        char b[60];va_list args;va_start(args,fmt);std::vsnprintf(b,1+476/(h/2),fmt,args);va_end(args);
        c.text(32,y,h,b);
    }
};
template<class C> void drawEvidence(C& c,const PositionEvidence& s,const ridebook::RideSession& trip,
        const ridebook::Timetable& tt,uint32_t now,unsigned sheet,bool enabled,unsigned recent,int used,int view){
    header(c,"Position evidence");
    EvidenceInk<C> ink{c};
    auto& d=s.density;auto& a=s.anchor;auto& e=s.estimate;auto& f=e.point;
    auto key=trip.displayTrain();auto q=tt.plan(key);
    auto label=[&](ridebook::RunKey k){return k.run>=0?tt.label(k.run):"GPS";};
    const char* origin=trip.selected.run>=0?"Selected":trip.service.run>=0?"Matched":"Guess";
    int nearest=-1;
    if(f.ok && d.n)for(unsigned j=0;j<q.n;++j)if(!(q.flags(j)&2) &&
        (nearest<0 || fabsf(q.stop(j).chain-s.centre)<fabsf(q.stop(nearest).chain-s.centre)))nearest=j;
    if(nearest>=0){
        ink.line(120,16,"%s: %.20s / %s",origin,label(key),s.source);
        ink.line(146,24,"%+.0f m from %s",(s.centre-q.stop(nearest).chain)*s.dir,tt.name(q.stop(nearest).id));
    }else{
        ink.line(120,16,"Map: %s",s.source);
        ink.line(146,24,"%s",s.onFoot?"Unassigned":d.n?"Rail position":"Waiting for a route estimate");
    }
    if(d.n){
        // One row per distinct railway, in the same order as the path list.
        // Share the horizontal and vertical scales, including small alternatives.
        float span=s.span(),width=span/59;
        unsigned lanes=s.profiles.count;
        float peaks[MapAxes::Slots]{},sum=0,bins[119];
        for(unsigned k=0;k<lanes;++k){
            float top=0;
            for(int i=-59;i<=59;++i){
                bins[i+59]=s.column(k,i,width);
                top=std::max(top,bins[i+59]);
            }
            peaks[k]=bandHeight(top);sum+=peaks[k];
        }
        float scale=sum>0?(66-2*(lanes-1))/sum:0;
        int y=186;
        for(unsigned k=0;k<lanes;++k){
            int height=int(lroundf(scale*peaks[k]));
            y=std::min(252,y+height);
            for(int i=-59;i<=59;++i){
                float mass=lanes==1?bins[59+i]:s.column(k,i,width);
                int h=int(lroundf(scale*bandHeight(mass)));
                if(h)c.box(268+4*i,y-h,4,h);
            }
            if(k+1<lanes && height)c.box(32,y,476,1);
            y+=2;
        }
        c.box(32,252,476,2);c.box(269,254,2,7);
        ink.line(264,16,"-%.0f m",span);c.text(246,264,16,lanes>1?"Marker":"Median");
        char right[20];std::snprintf(right,sizeof(right),"+%.0f m",span);c.text(508-8*int(strlen(right)),264,16,right);
        unsigned first=(sheet%((d.n+3)/4))*4;
        ink.line(300,16,"%s   /   distance from %s%s",d.partial?"Partial set":"Path weights",lanes>1?"marker":"median",d.n>4?"   (tap for more)":"");
        for(unsigned j=first;j<d.n && j<first+4;++j){
            auto& p=d.paths[j];int y=326+36*int(j-first);
            unsigned lane=s.profiles.lane(j);
            float pct=100*p.mass/d.total;
            char weight[12];std::snprintf(weight,sizeof(weight),"%.1f%%",pct);
            const char* share=pct>0 && pct<.1f?"<0.1%":pct>99.9f && d.n>1?">99.9%":weight;
            const char* name=j==s.area?"Unmatched":label(p.key);
            if(lanes>1)ink.line(y,24,"%6s  [%u] %.9s",share,lane+1,name);
            else ink.line(y,24,"%6s  %.13s",share,name);
            char phase[12];int stop=std::clamp(int(lroundf(100*p.atStop)),0,100);
            if(std::isfinite(s.axis[lane].left)){
                // Local track hypotheses have no timetable dwell state.
                float left=s.axis[lane].left;
                if(fabsf(left)>=.5f){
                    if(fabsf(left)>=1000)std::snprintf(phase,sizeof(phase),"%.0fkm %c",fabsf(left)*.001f,left>0?'L':'R');
                    else std::snprintf(phase,sizeof(phase),"%.0f m %c",fabsf(left),left>0?'L':'R');
                    c.text(296,y,24,phase);
                }
            }else if(j!=s.area){
                std::snprintf(phase,sizeof(phase),"%d%% stop",stop);
                c.text(296,y,24,!stop?"run":stop==100?"stop":phase);
            }
            float offset=s.axis[lane].offset(p.chain);
            char dx[20];
            if(fabsf(offset)>=1000)std::snprintf(dx,sizeof(dx),"%+.0f km",offset*.001f);
            else std::snprintf(dx,sizeof(dx),"%+.0f m",fabsf(offset)<.5f?0.f:offset);
            c.text(508-12*int(strlen(dx)),y,24,dx);
        }
    }else{
        c.text(32,228,24,"The band follows the railway.");
        c.text(32,268,24,"Width shows relative likelihood.");
        c.text(32,346,16,"A timed rail fix or a planned ride supplies a location.");
        c.text(32,380,16,"Choose a service in Matching trains > From / To.");
    }
    c.box(32,476,476,1);
    if(used>=0 && view>=0)ink.line(490,16,"RECEIVER   /   %d used, %d in view   /   samples: %u",used,view,recent);
    else if(used>=0)ink.line(490,16,"RECEIVER   /   %d used   /   samples: %u",used,recent);
    else if(view>=0)ink.line(490,16,"RECEIVER   /   %d in view   /   samples: %u",view,recent);
    else ink.line(490,16,"RECEIVER   /   samples: %u",recent);
    if(a.fix.utc){
        if(!d.n)ink.line(518,24,"Last fix %lu s ago",(unsigned long)((now-a.at)/1000));
        else ink.line(518,24,"%+.0f m at fix   %lu s ago",(a.measured()-s.centre)*s.dir,(unsigned long)((now-a.at)/1000));
        char speed[20]="unknown";if(std::isfinite(a.mps))std::snprintf(speed,sizeof(speed),"%.0f km/h",a.mps*3.6f);
        ink.line(550,16,"Speed %s   /   fix spread %.0f m   /   %u events",speed,a.sigma,trip.events.n);
    }else{
        ink.line(518,24,"%s",(e.reports || e.views)?"Timetable + reception":s.clockOnly?"Timetable only":d.n?s.source:"Waiting for a timed rail fix");
        if(s.clockOnly)ink.line(550,16,"Time spread %.0f s",e.clockSpread);
    }
    c.box(32,582,476,1);
    if(trip.selected.run>=0)ink.line(596,16,"TIMETABLE   /   selected train: %.24s",label(key));
    else ink.line(596,16,"TIMETABLE   /   %u candidates",trip.service.candidates);
    if(f.ok && unsigned(f.next)<q.n){
        char time[12];scheduleClock(time,q.clock(q.arr(f.next)));
        ink.line(622,24,"%.21s  %s  %+d s",tt.name(q.stop(f.next).id),time,f.delay);
        if(e.reports || e.views)ink.line(655,16,"RF %u / sky %u / shift %+.0f s / spread %.0f m",e.reports,e.views,e.shift,e.positionSpread);
        else if(std::isfinite(e.measuredLag))ink.line(655,16,"Lag %+.0f s   /   time spread %.0f s   /   position %.0f m",e.measuredLag,e.clockSpread,e.positionSpread);
        else ink.line(655,16,"Position spread %.0f m",e.positionSpread);
    }else if(d.n)ink.line(622,24,"Position spread %.0f m",e.positionSpread);
    else ink.line(622,24,"Waiting for a timed service");
    c.box(32,690,476,1);
    if(e.departure.call>=0 && unsigned(e.departure.call)<q.n){
        ridebook::DepartureFactors v;
        ridebook::departureBelief(q,a.fix,a.mps,a.sigma,a.paceFrom,a.station,&trip.events,&v);
        int i=e.departure.call;char time[12];scheduleClock(time,q.clock(q.dep(i)));
        ink.line(705,16,"AT LAST FIX   /   %.24s departs %s",tt.name(q.stop(i).id),time);
        ink.line(734,24,"Waiting %.1f%%    Left %.1f%%",100*e.departure.waiting,100*(1-e.departure.waiting));
        ink.line(773,16,"Wait odds: plan %.0f x place %.3g",v.timetable,v.position);
        ink.line(801,16,"           x motion %.3g x visit %.3g",v.motion,v.visit);
    }else if(f.ok){
        ink.line(705,16,"CURRENT FORECAST   /   %s",f.platform?"station stop":"running");
        ink.line(734,24,"%.0f km/h   Plan %.0f km/h",f.speed*3.6f,f.scheduleMps*3.6f);
        if(s.clockOnly)c.text(32,778,16,*s.hint?s.hint:"Station time from the chosen service.");
        else if(f.platform)ink.line(778,16,"%s",a.station==f.atStation?"Measured station visit":"Predicted stop. Dwell uses measured visits.");
        else if(a.fix.utc){
            float pace=ridebook::legPace(q,a);
            if(std::isfinite(pace))ink.line(767,16,"Recent measured pace %.0f km/h",pace*3.6f);
            if(f.blend)ink.line(790,16,"Speed: GPS %.0f%% + pace %.0f%% + timetable %.0f%%",
                100*f.gpsWeight,100*f.paceWeight,100*(1-f.gpsWeight-f.paceWeight));
            ink.line(814,16,"Speed spread %.1f km/h   /   %s",e.speedSpread*3.6f,e.speedKnown?"consistent":"uncertain");
        }
    }else c.text(32,742,16,"The forecast updates with each observation.");
    outline(c,DensityButton);c.text(74,875,24,enabled?"Hide probability band on map":"Show probability band on map");
    c.text(32,930,16,"Wider band = more likely. Hold S3 to toggle.");
}
}
