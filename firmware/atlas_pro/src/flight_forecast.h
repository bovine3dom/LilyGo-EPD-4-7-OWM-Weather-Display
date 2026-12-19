// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "flight_energy.h"
namespace badge {
// A snapshot is an estimator output. Keep every dated service key, the
// displayed point and the weighted map positions from this exact query.
struct FlightForecast {
    static constexpr unsigned Capacity=512,PerRow=4,Rows=2+Capacity/PerRow;
    static_assert(offsetof(FlightRow,tod)==16 && offsetof(FlightRow,line)==64 && sizeof(float)==4);
    uint32_t last=0;
    unsigned saved=0,empty=0,partial=0,invalid=0,busy=0,pressure=0,unavailable=0;
    unsigned lastPressure=0,lastUnavailable=0,lastDeferred=0;
    bool due(uint32_t now)const{return !(saved+busy) || now-last>=15000;}

    template<class Passage> static void routes(FlightRow& h,Passage& passage,const MapEstimate* e){
        h.line=0;
        if(!e || !e->visible() || e->axes.graph!=&passage || !passage.ready())return;
        h.line=passage.branches();
        auto a=passage.branch(0).trip.selected;
        h.station=a.run;h.date=a.date;
        if(h.line>=2){
            auto b=passage.branch(1).trip.selected;
            h.chain=b.run;h.prior=b.date;
        }
    }

    // The writer supplies Rows free slots. Only publish points if the
    // complete retained mass fits, including every alternative platform.
    static unsigned encode(FlightRow* out,FlightRow base,const MapEstimate* estimate){
        auto& h=out[0];h=base;h.kind=FlightRow::Forecast;h.sigma=1;h.run=0;h.groups=0;
        if(!estimate || !estimate->visible())return 1;
        auto& e=*estimate;auto& d=*e.density();
        // Word 31 is spare in type 24. Older records have UINT16_MAX here.
        h.spread=uint16_t(lroundf(65534.f*std::clamp(d.omittedMass,0.f,1.f)));
        h.flags|=4|(d.partial?2:0)|(e.scheduleOnly?8:0)|(e.train.point.platform?64:0);
        h.x=lroundf(e.pose.p.x);h.y=lroundf(e.pose.p.y);
        h.speed=std::min(e.train.reports,32767u);h.planned=std::min(e.train.views,32767u);
        if(e.speedKnown)h.predicted=std::clamp(lroundf(e.pose.v*10),0L,32767L);
        if(e.train.point.ok)h.delay=std::clamp(e.train.point.delay,-32767,32767);
        // Layout 2 has one additional alignment on the local network.
        // Its service key is the same as the first scheduled alignment.
        if(h.line>0 && e.axes.localEnd)h.sigma=2;
        bool walking=h.line==-1 && e.axes.onFoot;
        bool area=!walking && e.axes.area<d.n;
        // Layouts 6–8 pack the same grids as 3–5 into paired marginals.
        if(walking)h.sigma=6;
        if(area)h.sigma+=6;
        auto branch=[&](unsigned j){
            if(area && e.axes.plane(j))return 255;
            return h.line<=0?int(j):e.axes.local(j)?int(h.line):e.axes.origin[j].id;
        };
        if(h.line>0 || area)h.course=branch(e.axes.onFoot?e.axes.area:0);
        unsigned n=0;float sum=0;
        auto emit=[&](unsigned j,float x,float y,float weight){
            if(n>=Capacity || !(weight>0) || !std::isfinite(x) || !std::isfinite(y))return false;
            int id=branch(j);
            if(!(area && e.axes.plane(j)) &&
               (id<0 || id>=(h.line>0?h.line+int(h.sigma==2 || h.sigma==8):field::BeamSize)))return false;
            unsigned slot=n%PerRow;
            auto& r=out[1+n/PerRow];
            if(!slot){
                r=FlightRow{};r.kind=FlightRow::Points;r.boot=h.boot;r.ms=h.ms;r.utc=h.utc;
                r.flags=1;r.sigma=n/PerRow;r.listed=0;r.view=h.view;
            }
            float v[]={x,y,weight};auto bytes=reinterpret_cast<uint8_t*>(&r);
            std::memcpy(bytes+16+slot*sizeof(v),v,sizeof(v));bytes[64+slot]=uint8_t(id);
            ++r.listed;++n;sum+=weight;return true;
        };
        bool complete=(e.axes.trace || e.axes.area==0) && forecastPoints<true>(e,
            [&](unsigned j,float s){return e.axes.at(j,s).p;},emit);
        if(!complete || !(fabsf(sum-1)<.0001f)){
            h.flags|=128;return 1;
        }
        h.run=n;h.groups=(n+PerRow-1)/PerRow;
        if(h.line>2){
            if(h.line>int(MapAxes::Services) || e.axes.dated!=unsigned(h.line)){h.run=h.groups=0;h.flags|=128;return 1;}
            // Append one checked row of extra keys, in branch order.
            auto& r=out[1+h.groups];r=FlightRow{};r.kind=FlightRow::Points;r.flags=2;
            r.boot=h.boot;r.ms=h.ms;r.utc=h.utc;r.view=h.view;r.sigma=h.groups++;r.listed=h.line-2;
            for(unsigned k=0;k<r.listed;++k){
                auto key=e.axes.routes[k+2].key;
                uint32_t pair[2]={uint32_t(key.run),key.date};
                std::memcpy(reinterpret_cast<uint8_t*>(&r)+16+8*k,pair,8);
            }
        }
        for(unsigned i=1;i<=h.groups;++i)out[i].groups=h.groups;
        return 1+h.groups;
    }
    template<class Media> void record(Media& media,FlightRow base,const MapEstimate* e){
        static_assert(Media::ForecastRoom>=Rows);
        last=base.ms;uint8_t flags=0;
        // Type 24 has five unused receiver bytes. Report pressure since the
        // previous accepted snapshot without consuming a single raw slot.
        base.listed=254;
        base.quality=int8_t(media.pending&255);base.signal=int8_t(media.pending>>8);
        base.good=int8_t(std::min(255u,pressure-lastPressure));
        base.used=int8_t(std::min(255u,unavailable-lastUnavailable));
        base.fourth=int8_t(std::min(255u,media.deferred-lastDeferred));
        if(!media.forecast(Rows,[&](FlightRow* out){
            auto n=encode(out,base,e);flags=out->flags;return n;
        })){
            ++busy;
            if(media.verified())++pressure;else ++unavailable;
            return;
        }
        lastPressure=pressure;lastUnavailable=unavailable;lastDeferred=media.deferred;
        ++saved;empty+=!(flags&4);partial+=bool(flags&2);invalid+=bool(flags&128);
    }
};
}
