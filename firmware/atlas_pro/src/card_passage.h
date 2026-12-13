// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"
#include "card_chart.h"
#include "../../../tools/ridebook/leg_speed.hpp"
#include "../../../tools/ridebook/route_card.hpp"

namespace badge::card {
// Two alternative corridors for the same train, date and call. Keep the route
// posterior through a gap. A shared track or an uninformative fix leaves it intact.
class RouteOdds {
    float logOdds=0;
    int64_t last=0;
public:
    void start(float first){logOdds=std::log(first/(1-first));last=0;}
    float primary()const{return 1.f/(1.f+std::exp(-logOdds));}
    void observe(int64_t utc,float first,float other,float sigma){
        if(utc<=last || !(first>=0 && other>=0 && sigma>=0))return;
        // A 40 m strip covers adjacent tracks and map error. Beyond the strip a
        // heavy tail lets a later fix undo a wrong turn. Temper correlated epochs.
        auto loss=[&](float d){
            float e=std::max(0.f,d-40.f);
            return std::log1p(e*e/(900+sigma*sigma));
        };
        float evidence=loss(other)-loss(first);
        if(!evidence)return;
        float weight=last?std::min(.5f,float(utc-last)/12):.5f;
        logOdds=std::clamp(logOdds+weight*evidence,-7.f,7.f);
        last=utc;
    }
};

// Retain the complete leg(s) in PSRAM. Only measured positions can update
// the two clocks. Route inference supplies neither station visits nor GPS fixes.
class CardPassage {
    struct Branch {
        sd::CurveLeg leg;
        sd::CurveVertex points[4097];
        int64_t previous=0;
        uint32_t distance=0;
        int delay=0;
        bool estimated=false,moving=false;
        float variance=0;
        ridebook::LegSpeed forecast{0,0,0};
        void reset(){previous=0;estimated=moving=false;}
    } paths[2];
    sd::RouteCard route;
    sd::Hit call{};
    RouteOdds odds;
    unsigned count=0;
    int64_t depart=0,arrive=0,last=0;
    uint32_t tick=0;
    unsigned preferred()const{return count==2 && odds.primary()<.5f;}
    bool same(const CardTrain& t)const{
        return sd::same(call.key,t.match.at.key) && call.seq==t.match.at.seq &&
            depart==t.departure && arrive==t.next.utc;
    }
    float update(Branch& b,const sd::ReceiverEpoch& fix){
        auto offline=[](uint32_t,uint8_t*){return false;};
        sd::LocatedFix p;
        auto& leg=b.leg;
        unsigned radius=unsigned(std::max(40.f,3*fix.sigmaM));
        auto status=route.locateFix(offline,leg,{fix.lat*10,fix.lon*10},0,leg.lengthCm(),radius,p);
        if(status!=sd::FixStatus::Ok){
            // A distant fix can distinguish two routes. Cap the loss so an
            // observation far from both tracks leaves the odds unchanged.
            b.reset();return status==sd::FixStatus::NoMatch?std::min(750.f,p.lateralMetres):NAN;
        }
        int64_t dt=fix.utc-b.previous,ds=int64_t(p.progressCm)-b.distance;
        bool coherent=b.previous && dt<=10 && ds>=-5000 && ds<=12000*dt+5000;
        b.previous=fix.utc;b.distance=p.progressCm;
        int64_t expected;
        b.estimated=coherent && b.distance>=12000 && leg.lengthCm()-b.distance>=12000 &&
                    route.referencePassageUtc(leg,depart,arrive,b.distance,expected);
        if(b.estimated)b.delay=int(fix.utc-expected);
        // Only a connected rail path supplies a map axis. A publisher
        // curve can have long chords cutting across a valley.
        float v=fix.kmh/3.6f;
        b.moving=b.estimated && leg.inferred() && v>=2 && v<=ridebook::LegSpeed::Top && ds>0 &&
                 fabsf(.01f*ds-v*dt)<=std::max(40.f,4*fix.sigmaM)+.5f*dt*dt;
        if(b.moving){
            b.variance=fix.sigmaM*fix.sigmaM+p.lateralMetres*p.lateralMetres+64; // 8 m map tolerance
            auto run=ridebook::LegSpeed::scheduled(.01f*leg.lengthCm(),float(arrive-depart));
            b.forecast=run.remaining(.01f*(leg.lengthCm()-b.distance),v,NAN);
        }
        return p.lateralMetres;
    }
public:
    void clear(){count=0;last=0;route.remove();for(auto& path:paths)path.reset();}
    bool ready()const{return count!=0;}
    bool inferred()const{return ready() && paths[0].leg.inferred();}
    unsigned branches()const{return count;}
    float primaryWeight()const{return count==2?odds.primary():count==1?1.f:0.f;}
    bool minutes(int& m)const{
        // A weighted median selects a supported branch, never an average across two lines.
        auto& p=paths[preferred()];
        if(!count || !p.estimated)return false;
        m=(p.delay+(p.delay<0?-30:30))/60;return true;
    }
    void prepare(RideFiles files,const RideLookup& search,const CardTrain& t,bool identified){
        if(!identified || !t.departure || t.next.utc<=t.departure || !files.refs || !files.open ||
           !files.refs->curves.bytes){clear();return;}
        if(ready() && same(t))return;
        clear();
        MapBytes f;auto& layer=files.refs->curves;
        if(!files.open(files.ctx,2,layer,f) || f.len!=layer.bytes)return;
        auto get=[&](uint32_t page,uint8_t* out){return page<f.len/4096 && f.get(page*4096,out,4096);};
        uint8_t edition[32],digest[32],flags;search.planet(edition,digest);
        auto& a=paths[0];auto& b=paths[1];
        if(!route.open(get,f.len,edition,digest) ||
           route.leg(get,t.run,t.match.at.seq,a.leg,flags)!=sd::PathStatus::Ok ||
           !route.retain(get,a.leg,a.points))return;
        if(a.leg.paired()){
            if(!route.alternative(get,a.leg,b.leg) || !route.retain(get,b.leg,b.points))return;
            auto p=route.shorterPrior();
            auto first=a.leg.lengthCm(),second=b.leg.lengthCm();
            odds.start(first==second?.5f:first<second?p:1-p);
        }
        call=t.match.at;depart=t.departure;arrive=t.next.utc;count=a.leg.paired()?2:1;
    }
    void observe(const sd::ReceiverEpoch& fix){
        if(!count || fix.utc<=last || !(fix.sigmaM>=0 && fix.sigmaM<=40) ||
           fix.utc<depart-300 || fix.utc>arrive+3600 ||
           fix.lat< -9000000 || fix.lat>9000000 || fix.lon< -18000000 || fix.lon>18000000)return;
        last=fix.utc;tick=fix.ms;
        auto d=update(paths[0],fix);
        if(count==2)odds.observe(fix.utc,d,update(paths[1],fix),fix.sigmaM);
    }
    // A newer receiver epoch invalidates this forecast even while the
    // station reader is busy. The local graph then owns the estimate.
    bool follows(uint32_t lastFix)const{return count && lastFix==tick && paths[preferred()].moving;}
    field::Pose trace(field::Axis axis,float shift,float* reached=nullptr)const{
        if(unsigned(axis.id)>=count)return {{},{},0,-1,field::Free};
        auto& leg=paths[axis.id].leg;
        float at=std::clamp(axis.s+shift,0.f,.01f*leg.lengthCm());
        if(reached)*reached=at-axis.s;
        auto cm=std::min(uint32_t(at*100+.5f),leg.lengthCm());
        auto chord=leg.chord(cm);
        if(!chord)return {{},{},0,-1,field::Free};
        auto& a=chord[0];auto& b=chord[1];
        auto from=RailChart::fine(a.x,a.y),delta=RailChart::fine(b.x,b.y)-from;
        auto xy=from+delta*(float(cm-a.cm)/(b.cm-a.cm));
        return {xy,delta*(1/std::max(.01f,field::norm(delta))),0,axis.id,field::Coasting};
    }
    // Network interface for the common probability ribbon. Each clock
    // follows its own axis. Time is elapsed seconds from the measured fix.
    bool component(float age,int i,field::Component& out,field::TravelLimit={})const{
        if(unsigned(i)>=count || !(age>=0))return false;
        int which=i^preferred();
        auto& branch=paths[which];
        if(!branch.moving)return false;
        auto& run=branch.forecast;
        auto p=run.at(age);
        float position=branch.distance*.01f+p.metres;
        field::Axis axis{which,1,std::min(position,branch.leg.lengthCm()*.01f)};
        auto pose=trace(axis,0);pose.v=p.mps;
        if(age>=run.duration)pose.state=field::Stale;
        float w=which?1-primaryWeight():primaryWeight();
        out={axis,pose,age,run.start,-logf(w),branch.variance,0,1,p.metres};
        return true;
    }
};
}
