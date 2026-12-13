// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"
#include "../../../tools/ridebook/route_card.hpp"

namespace badge::card {
// Route geometry supplies a scheduled clock for a measured location. It never creates a fix,
// a station visit or a marker. Retain the whole qualifying leg so motion needs no disk access.
class CardPassage {
    sd::RouteCard route;
    sd::CurveLeg leg;
    sd::CurveVertex points[4097];
    sd::Hit call{};
    bool active=false,estimated=false;
    int64_t depart=0,arrive=0,previous=0;
    uint32_t distance=0;
    int delay=0;
    bool same(const CardTrain& t)const{
        return sd::same(call.key,t.match.at.key) && call.seq==t.match.at.seq &&
            depart==t.departure && arrive==t.next.utc;
    }
public:
    void clear(){active=estimated=false;previous=0;route.remove();}
    bool ready()const{return active;}
    bool inferred()const{return active && leg.inferred();}
    bool minutes(int& m)const{
        if(!estimated)return false;
        m=(delay+(delay<0?-30:30))/60;return true;
    }
    void prepare(RideFiles files,const RideLookup& search,const CardTrain& t,bool identified){
        if(!identified || !t.departure || t.next.utc<=t.departure || !files.refs || !files.open ||
           !files.refs->curves.bytes){clear();return;}
        if(active && same(t))return;
        clear();
        MapBytes f;auto& layer=files.refs->curves;
        if(!files.open(files.ctx,2,layer,f) || f.len!=layer.bytes)return;
        auto get=[&](uint32_t page,uint8_t* out){return page<f.len/4096 && f.get(page*4096,out,4096);};
        uint8_t edition[32],digest[32],flags;search.planet(edition,digest);
        if(!route.open(get,f.len,edition,digest) ||
           route.leg(get,t.run,t.match.at.seq,leg,flags)!=sd::PathStatus::Ok ||
           !route.retain(get,leg,points))return;
        call=t.match.at;depart=t.departure;arrive=t.next.utc;active=true;
    }
    void observe(const sd::ReceiverEpoch& fix){
        if(!active || fix.utc<=previous || !(fix.sigmaM>=0 && fix.sigmaM<=40) ||
           fix.utc<depart-300 || fix.utc>arrive+3600 ||
           fix.lat< -9000000 || fix.lat>9000000 || fix.lon< -18000000 || fix.lon>18000000)return;
        auto offline=[](uint32_t,uint8_t*){return false;};
        sd::LocatedFix p;
        auto status=route.locateFix(offline,leg,{fix.lat*10,fix.lon*10},0,leg.lengthCm(),
                                    unsigned(std::max(40.f,3*fix.sigmaM)),p);
        if(status!=sd::FixStatus::Ok){estimated=false;previous=0;return;}
        int64_t dt=fix.utc-previous,ds=int64_t(p.progressCm)-distance;
        bool coherent=previous && dt<=10 && ds>=-5000 && ds<=12000*dt+5000;
        previous=fix.utc;distance=p.progressCm;
        // Station clocks take precedence near either platform. Two measured fixes check progress.
        if(distance<12000 || leg.lengthCm()-distance<12000){estimated=false;return;}
        int64_t expected;
        if(!coherent || !route.referencePassageUtc(leg,depart,arrive,distance,expected)){estimated=false;return;}
        delay=int(fix.utc-expected);estimated=true;
    }
};
}
