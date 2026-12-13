// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"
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
        bool estimated=false;
        void reset(){previous=0;estimated=false;}
    } paths[2];
    sd::RouteCard route;
    sd::Hit call{};
    RouteOdds odds;
    unsigned count=0;
    int64_t depart=0,arrive=0,last=0;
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
        auto& p=paths[count==2 && odds.primary()<.5f];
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
        last=fix.utc;
        auto d=update(paths[0],fix);
        if(count==2)odds.observe(fix.utc,d,update(paths[1],fix),fix.sigmaM);
    }
};
}
