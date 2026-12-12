// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "trip_screens.h"
#include "../../../tools/ridebook/rail_fusion.hpp"
#include <cstdarg>

namespace badge {
struct PositionEvidence {
    ridebook::PositionDensity density;
    ridebook::RailEstimate estimate;
    ridebook::TunnelAnchor anchor;
    int dir=1;
    float centre=-1;
    bool clockOnly=false,receiverOnly=false;
    const char* source="";char hint[60]{};
    // Read the bank only when this frame used it. A track change or a new selection
    // can otherwise expose the previous railway's cached distances.
    void read(const ridebook::Timetable& tt,const ridebook::RideSession& trip,const ridebook::RailFusion& bank,
              const ridebook::TunnelAnchor& live,uint32_t now,const ridebook::RailEstimate& e,
              const char* origin,float marker,bool queried,bool planOnly){
        estimate=e;source=origin;hint[0]=0;clockOnly=planOnly;receiverOnly=false;centre=marker;anchor={};
        auto& d=density;d.total=0;d.n=0;d.partial=false;
        auto& p=e.point;
        if(planOnly && p.ok){
            // A cold-start prior only: 30 s of timing error and 120 m of position error.
            // Keep it out of the measured ride and the service matcher.
            estimate.positionSpread=hypotf(120.f,p.speed*30.f);
            d.add(trip.selected,p.chain,estimate.positionSpread,1,p.platform);
        }else if(queried){
            anchor=ridebook::measuredAnchor(tt,trip,live,now);
            bank.describe(tt,trip,anchor,now,d);
            if(!d.n && anchor.fix.utc && now-anchor.at<=3000 && anchor.fix.chain>=0){
                receiverOnly=true;
                d.add({},anchor.fix.chain,anchor.sigma,1,false);
            }
        }
        if(centre<0 && d.n)centre=d.paths[0].chain;
        dir=p.dir?p.dir:anchor.fix.dir?anchor.fix.dir:1;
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
        const ridebook::Timetable& tt,uint32_t now,unsigned sheet,bool enabled,unsigned fades,int used,int view){
    header(c,"Position evidence");
    EvidenceInk<C> ink{c};
    auto& d=s.density;auto& a=s.anchor;auto& e=s.estimate;auto& f=e.point;
    auto key=trip.displayTrain();auto q=tt.plan(key);
    auto label=[&](ridebook::RunKey k){return k.run>=0?tt.label(k.run):"GPS";};
    const char* origin=trip.selected.run>=0?"Selected":trip.service.run>=0?"Matched":"Guess";
    int nearest=-1;
    if(s.centre>=0)for(unsigned j=0;j<q.n;++j)if(!(q.flags(j)&2) &&
        (nearest<0 || fabsf(q.stop(j).chain-s.centre)<fabsf(q.stop(nearest).chain-s.centre)))nearest=j;
    if(nearest>=0){
        ink.line(120,16,"%s: %.20s / %s",origin,label(key),s.source);
        ink.line(146,24,"%+.0f m from %s",(s.centre-q.stop(nearest).chain)*s.dir,tt.name(q.stop(nearest).id));
    }else{
        ink.line(120,16,"Map: %s",s.source);
        ink.line(146,24,"%s",d.n?"Rail position":"Waiting for a route estimate");
    }
    if(d.n){
        // Profile on the same axis as the map, with a tick under the current position.
        float span=50,peak=d.peak();
        for(unsigned j=0;j<d.n;++j){auto& p=d.paths[j];span=std::max(span,fabsf(p.chain-s.centre)+3*p.sigma);}
        span=ceilf(span/50)*50;
        for(int i=-59;i<=59;++i){
            float rho=d.density(s.centre+s.dir*span*i/59);
            int h=std::min(66,int(lroundf(66*rho/peak)));if(h)c.box(268+4*i,252-h,4,h);
        }
        c.box(32,252,476,2);c.box(269,254,2,7);
        ink.line(264,16,"-%.0f m",span);c.text(246,264,16,"Centre");
        char right[20];std::snprintf(right,sizeof(right),"+%.0f m",span);c.text(508-8*int(strlen(right)),264,16,right);
        unsigned first=(sheet%((d.n+3)/4))*4;
        ink.line(300,16,"%s   /   distance from centre%s",d.partial?"Partial set":"Path weights",d.n>4?"   (tap for more)":"");
        for(unsigned j=first;j<d.n && j<first+4;++j){
            auto& p=d.paths[j];int y=326+36*int(j-first);
            ink.line(y,24,"%5.1f%%  %.13s",100*p.mass/d.total,label(p.key));
            c.text(296,y,24,s.receiverOnly?"fix":p.platform?"stop":"run");
            char dx[20];std::snprintf(dx,sizeof(dx),"%+.0f m",(p.chain-s.centre)*s.dir);
            c.text(508-12*int(strlen(dx)),y,24,dx);
        }
    }else{
        c.text(32,228,24,"The band follows the railway.");
        c.text(32,268,24,"Width shows relative likelihood.");
        c.text(32,346,16,"A timed rail fix or a planned ride supplies a location.");
        c.text(32,380,16,"Choose a service in Matching trains > From / To.");
    }
    c.box(32,476,476,1);
    ink.line(490,16,"RECEIVER   /   %d used, %d in view   /   fades: %u",used,view,fades);
    if(a.fix.utc){
        if(s.centre<0)ink.line(518,24,"Last fix %lu s ago",(unsigned long)((now-a.at)/1000));
        else ink.line(518,24,"%+.0f m at fix   %lu s ago",(a.fix.chain-s.centre)*s.dir,(unsigned long)((now-a.at)/1000));
        char speed[20]="unknown";if(std::isfinite(a.mps))std::snprintf(speed,sizeof(speed),"%.0f km/h",a.mps*3.6f);
        ink.line(550,16,"Speed %s   /   fix spread %.0f m   /   %u events",speed,a.sigma,trip.events.n);
    }else{
        ink.line(518,24,"%s",s.clockOnly?"Timetable only":"Waiting for a timed rail fix");
        if(s.clockOnly)c.text(32,550,16,"Assumed spread: 30 s in time and 120 m in position.");
    }
    c.box(32,582,476,1);
    if(trip.selected.run>=0)ink.line(596,16,"TIMETABLE   /   selected train: %.24s",label(key));
    else if(trip.tunnelGuess.run>=0)ink.line(596,16,"TIMETABLE   /   tunnel vote: %.18s x2",label(trip.tunnelGuess));
    else ink.line(596,16,"TIMETABLE   /   %u candidates   /   no tunnel vote",trip.service.candidates);
    if(f.ok && unsigned(f.next)<q.n){
        char time[12];scheduleClock(time,q.clock(q.arr(f.next)));
        ink.line(622,24,"%.21s  %s  %+d s",tt.name(q.stop(f.next).id),time,f.delay);
        if(std::isfinite(e.measuredLag))ink.line(655,16,"Lag %+.0f s   /   time spread %.0f s   /   position %.0f m",e.measuredLag,e.clockSpread,e.positionSpread);
        else ink.line(655,16,"Position spread %.0f m",e.positionSpread);
    }else if(d.n)ink.line(622,24,"%s",s.receiverOnly?"GPS on the line":"Several possible paths");
    else ink.line(622,24,"Waiting for a timed service");
    c.box(32,690,476,1);
    if(e.departure.call>=0 && unsigned(e.departure.call)<q.n){
        ridebook::DepartureFactors v;
        ridebook::departureBelief(q,a.fix,a.mps,a.sigma,a.paceFrom,a.station,&trip,&v);
        int i=e.departure.call;char time[12];scheduleClock(time,q.clock(q.dep(i)));
        ink.line(705,16,"AT LAST FIX   /   %.24s departs %s",tt.name(q.stop(i).id),time);
        ink.line(734,24,"Waiting %.1f%%    Left %.1f%%",100*e.departure.waiting,100*(1-e.departure.waiting));
        ink.line(773,16,"Wait odds: plan %.0f x place %.3g",v.timetable,v.position);
        ink.line(801,16,"           x motion %.3g x visit %.3g",v.motion,v.visit);
    }else if(f.ok){
        ink.line(705,16,"CURRENT FORECAST   /   %s",f.platform?"station stop":"running");
        ink.line(734,24,"%.0f km/h   Plan %.0f km/h",f.speed*3.6f,f.scheduleMps*3.6f);
        if(s.clockOnly)c.text(32,778,16,*s.hint?s.hint:"Timing comes from the chosen service and the clock.");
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
