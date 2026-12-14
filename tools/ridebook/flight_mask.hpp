// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Host only. Freeze predictions at the entrance to each mask; the scorer receives raw fixes.
#include "../../firmware/atlas_pro/src/field_trips.h"
#include "../../firmware/atlas_pro/src/ride_flight.h"
#include "../../firmware/atlas_pro/src/ride_fix.h"
#include "rail_fusion.hpp"
#include <array>
#include <istream>
#include <vector>
namespace ridebook::mask {
using badge::FlightRow;
struct Maps {
    const badge::FieldTrips& lines;const badge::Book& book;const uint8_t* year;size_t bytes;
    std::vector<std::unique_ptr<badge::FieldTrips::Table>> tables;
    bool speeds;
    Maps(const badge::FieldTrips& f,const badge::Book& b,const uint8_t* y,size_t n,bool useSpeeds=true):
        lines(f),book(b),year(y),bytes(n),tables(f.count()+1),speeds(useSpeeds){}
    const Timetable* table(int i){if(i < -1 || i>=int(lines.count()))return nullptr;
        auto& t=tables[unsigned(i+1)];if(!t){auto tmp=std::make_unique<badge::FieldTrips::Table>();
            if(!lines.inspect(i,*tmp,year,bytes))return nullptr;
            if(!speeds)tmp->tt.limits=nullptr;
            t=std::move(tmp);}
        return &t->tt;
    }
    field::Pose pose(int line,float s,int dir=1)const{
        return line<0?book.routePose(s,dir,0,field::Coasting):lines.pose(line,s,dir,0,field::Coasting);
    }
    float length(int line)const{return line<0?book.routeLength():lines.length(line);}
};
struct Prediction {bool ok=false,velocity=false;field::V service{},fixed{},cruise{};float mps=0,lastMps=-1;};
struct Scores {
    unsigned starts=0,returns=0,missing=0,boundary=0,end=0,manual=0,confirmed=0;
    std::vector<float> rawHold,service,railHold,cruise,speed,lastSpeed,matchedService;
};
// Both the point benchmark and the distribution benchmark use this
// chronological reader. Only the anchor callback sees the new alignment.
class FlightStream {
protected:
    static constexpr unsigned Slack=3; // first sampled fix in [target, target+3 s]
    struct Seed {TunnelAnchor a{};RunKey key{};const Timetable* tt=nullptr;int dir=0;};
    struct Target {uint32_t utc,ms;field::V raw;int speed,sigma;};
    Maps& maps;Evidence events;Trail trail;ServicePace running;TrafficHistory traffic;
    virtual void boundary(bool eof)=0;
    virtual void radio(const FlightRow&){}
    virtual void target(const Target&)=0;
    virtual void start(const FlightRow&,const Seed&)=0;
private:
    int section=-2;
    uint32_t boot=0,lastUtc=0,lastTick=0;bool live=false;
    void cut(bool eof=false){
        boundary(eof);events={};trail={};running={};traffic={};section=-2;lastUtc=0;live=false;}
    void sectionAt(int line){if(section!=line){events={};trail={};running={};traffic={};section=line;}}
    Seed observe(const FlightRow& r){
        sectionAt(r.line);
        traffic.observe(r.utc,r.speed*.1f,r.x,r.y,r.sigma);
        if(r.sigma==255 || r.line < -1 || r.line>=int(maps.lines.count())){trail.interrupt();return {};}
        auto tt=maps.table(r.line);if(!tt){trail.interrupt();return {};}
        int dir=0;float mps=r.speed<0?NAN:r.speed*.1f;
        field::V course{};
        if(r.course>=0 && r.course<360){float rad=r.course*.01745329252f;
            course={std::sin(rad),std::cos(rad)};}
        if(!(r.flags&16)){
            // The chosen route can explain a wide fix. Recompute the same
            // projection and error radius using only this receiver epoch.
            trail.interrupt();
            if(r.line<0 || !(r.flags&1) || (r.flags&4) || r.run==65535 || !r.date)return {};
            RunKey key{r.run,r.date};auto q=tt->plan(key);
            if(q.n<2 || q.typical)return {};
            field::V raw{float(r.x),float(r.y)};
            auto on=maps.lines.on(r.line,raw,course,mps,0,400,q);
            badge::RideReading reading{r.tod,r.ms,r.utc,r.line,mps*3.6f,float(r.sigma),raw,on.loc,false,course};
            TunnelAnchor sample;
            badge::serviceAnchor(sample,{},reading,q,on.loc);
            if(!sample.fix.utc)return {};
            return {sample,key,tt,q.direction()};
        }
        if(r.chain<0 || r.chain>maps.length(r.line)+1){trail.interrupt();return {};}
        if(mps>2){
            float dot=field::dot(maps.pose(r.line,r.chain).d,course);
            if(std::fabs(dot)>.55f)dir=dot<0?-1:1;}
        Position p{r.utc,float(r.chain),dir,0,float(r.sigma),mps};trail.sample(p,std::isfinite(mps)?mps*3.6f:0,tt->anchors,tt->stations);
        if((r.flags&4) || r.run==65535 || !r.date)return {};
        RunKey k{r.run,r.date};auto q=tt->plan(k);if(q.n<2 || !q.active(r.utc) || q.typical)return {};
        int trainDir=q.stop(q.n-1).chain>q.stop(0).chain?1:-1;
        if(dir && dir!=trainDir)return {};
        if(r.flags&3)running.observe(k,trail,p);
        TunnelAnchor a{p,r.ms,0,0,mps,float(r.sigma),paceOrigin(trail,p)};
        if(mps>=0 && mps<1)a.crossFix={float(r.x),float(r.y),p.chain,a.sigma};
        return {a,k,tt,trainDir};
    }
public:
    unsigned fixes=0,damaged=0;
    explicit FlightStream(Maps& m):maps(m){}
    virtual ~FlightStream()=default;
    void bad(){++damaged;cut();}void finish(){cut(true);}
    void row(const FlightRow& r){
        if((live && r.boot!=boot) || r.kind==5)cut();
        live=true;boot=r.boot;
        if(r.kind==2){radio(r);return;}
        if(r.kind==6){sectionAt(r.line);events.add({r.station,r.utc,bool(r.flags&16),bool(r.flags&32)});return;}
        if(r.kind!=1 || !r.utc || r.x==INT32_MIN || r.y==INT32_MIN)return;
        if(lastUtc){uint32_t ticks=r.ms-lastTick;if(lastUtc==r.utc && ticks<=15000)return;
            if(r.utc<=lastUtc || std::abs(1000*(int64_t(r.utc)-lastUtc)-ticks)>2000){cut();live=true;boot=r.boot;}}
        ++fixes;lastUtc=r.utc;lastTick=r.ms;
        target({r.utc,r.ms,{float(r.x),float(r.y)},r.speed,r.sigma});
        start(r,observe(r));
    }
    bool read(std::istream& in){
        FlightRow r;
        while(in.read(reinterpret_cast<char*>(&r),sizeof(r))){
            if(r.tag!=0x31474c52 || r.crc!=record_crc(reinterpret_cast<uint8_t*>(&r),sizeof(r)-4))bad();
            else row(r);}
        if(in.gcount() || !in.eof())return false;
        finish();return true;
    }
};
class Replay final:public FlightStream {
    struct Window {bool open=false;uint32_t utc=0;uint8_t flags=0;field::V raw{};Prediction at[Slack+1]{};};
    Window windows[5]{};
    void boundary(bool eof)override{
        for(unsigned j=0;j<H.size();++j)if(windows[j].open){
            ++(eof?scores[j].end:scores[j].boundary);windows[j].open=false;}
    }
    void start(unsigned j,const FlightRow& r,const Seed& s){
        auto& w=windows[j];w={};w.open=true;w.utc=r.utc;w.flags=r.flags;w.raw={float(r.x),float(r.y)};++scores[j].starts;
        if(!s.tt)return;
        // Condition on exactly the service key available at the anchor. Use only prior observed events and running pace.
        RideSession ride;ride.started=true;ride.selected=s.key;ride.events=events;ride.trail=trail;ride.traffic=traffic;ride.running=running;
        RailFusion model;
        for(unsigned d=0;d<=Slack;++d){unsigned seconds=H[j]+d;
            auto e=model.at(*s.tt,ride,s.a,r.ms+1000*seconds);if(!e.point.ok || e.pastEnd)continue;
            auto& out=w.at[d];out.ok=true;out.service=maps.pose(r.line,e.point.chain).p;out.fixed=maps.pose(r.line,s.a.fix.chain).p;
            out.mps=e.point.speed;out.velocity=e.speedKnown;out.lastMps=s.a.mps;
            if(std::isfinite(out.lastMps))out.cruise=maps.pose(r.line,s.a.fix.chain+s.dir*out.lastMps*seconds).p;
        }
    }
    void target(unsigned j,const Target& r){
        auto& w=windows[j];if(!w.open)return;unsigned dt=r.utc-w.utc;if(dt<H[j])return;
        auto& out=scores[j];w.open=false;if(dt>H[j]+Slack){++out.missing;return;}
        ++out.returns;auto raw=r.raw;out.rawHold.push_back(field::norm(raw-w.raw));
        auto& p=w.at[dt-H[j]];if(!p.ok)return;
        if(w.flags&1)++out.manual;else if(w.flags&2)++out.confirmed;
        float err=field::norm(raw-p.service);out.service.push_back(err);out.railHold.push_back(field::norm(raw-p.fixed));
        if(std::isfinite(p.lastMps)){out.cruise.push_back(field::norm(raw-p.cruise));out.matchedService.push_back(err);}
        if(r.speed>=0 && p.velocity && std::isfinite(p.lastMps)){
            out.speed.push_back(std::abs(r.speed*.1f-p.mps));out.lastSpeed.push_back(std::abs(r.speed*.1f-p.lastMps));}
    }
    void target(const Target& r)override{
        for(unsigned j=0;j<H.size();++j)target(j,r);
    }
    void start(const FlightRow& r,const Seed& s)override{
        for(unsigned j=0;j<H.size();++j)if(!windows[j].open)start(j,r,s);
    }
public:
    static constexpr std::array<unsigned,5> H{30,120,300,1800,3600};
    Scores scores[H.size()]{};
    using FlightStream::FlightStream;
};
}
