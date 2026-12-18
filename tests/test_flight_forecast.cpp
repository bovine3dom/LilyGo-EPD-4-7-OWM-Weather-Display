// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/flight_forecast.h"
#include <cassert>
#include <cstdio>
using namespace badge;

// Two simultaneous station dwells at the same chainage on separate routes.
// A forecast that uses the first route's platforms twice collapses to zero.
int main(int argc,char**){
    FlightRow h,rows[FlightForecast::Rows];
    h.boot=901;h.ms=15000;h.utc=1797000000;h.tod=350;h.age=130000;h.line=2;
    h.station=71234;h.date=20798;h.chain=(1<<26)+91234;h.prior=20799;h.candidates=2;
    h.flags=16;
    ridebook::PositionDensity law;
    if(argc==3){
        // A service, an unlisted railway and an independent plane.
        law.add({},10,0,.75f,true);law.add({},20,0,.25f,false);
        ridebook::RailEstimate estimate;estimate.point={true,true,10,0,1};
        MapEstimate mixed;
        assert(mixed.service(estimate,&law,true,false,true,[](float s,int,float,field::State){
            return field::Pose{{s,0},{1,0},0,-1,field::Tracked};
        }));
        mixed.axes.trace=mixed.axes.localTrace=[](const void*,field::Axis,float s,float*){
            return field::Pose{{s,0},{1,0},0,-1,field::Tracked};
        };
        mixed.axes.origin[0]={0,1,0};
        mixed.axes.localBegin=1;mixed.axes.localEnd=2;
        mixed.includeArea(law,{60,80},50,.6f,.4f);h.line=1;
        auto n=FlightForecast::encode(rows,h,&mixed);
        assert(n>1 && rows[0].sigma==5 && rows[0].course==255 && rows[0].run==146);
        for(unsigned i=0;i<n;++i){
            rows[i].crc=ridebook::record_crc((uint8_t*)&rows[i],76);
            assert(std::fwrite(rows+i,sizeof(FlightRow),1,stdout)==1);
        }
        return 0;
    }
    if(argc>1){
        MapEstimate walk;walk.station(law,{0,0},30,40);h.line=-1;
        auto n=FlightForecast::encode(rows,h,&walk);
        assert(n==37 && rows[0].run==144 && rows[0].sigma==3);
        for(unsigned i=0;i<n;++i){
            rows[i].crc=ridebook::record_crc((uint8_t*)&rows[i],76);
            assert(std::fwrite(rows+i,sizeof(FlightRow),1,stdout)==1);
        }
        return 0;
    }
    law.add({},100,0,.75f,true);law.add({},100,0,.25f,true);
    ridebook::RailEstimate estimate;estimate.point={true,true,100,0,1};
    MapEstimate e;
    assert(e.service(estimate,&law,true,false,true,[](float,int,float,field::State){return field::Pose{};}));
    e.axes.trace=[](const void*,field::Axis,float,float*){assert(false);return field::Pose{};};
    uint8_t bytes[31]={};int32_t chain=100,east=60,north=80;
    std::memcpy(bytes,&chain,4);bytes[4]=2;bytes[6]=127;
    law.tracks={bytes,bytes+31};
    uint8_t alt[31];std::memcpy(alt,bytes,31);
    for(int pos:{7,19}){std::memcpy(alt+pos,&east,4);std::memcpy(alt+pos+4,&north,4);}
    e.axes.otherTracks={alt,alt+31};e.axes.origin[0].id=0;e.axes.origin[1].id=1;
    FlightEnergy live;FlightRow sample;live.start(sample,e,{0,0},5,[](float){return field::V{};});
    while(!live.step()){}
    assert(live.row.speed==4 && live.row.y==625);
    auto n=FlightForecast::encode(rows,h,&e);
    assert(n==2 && rows[0].run==4 && rows[1].listed==4);
    for(unsigned i=0;i<n;++i){
        rows[i].crc=ridebook::record_crc((uint8_t*)&rows[i],76);
        assert(std::fwrite(rows+i,sizeof(FlightRow),1,stdout)==1);
    }
    law.partial=true;law.omittedMass=.5f;
    assert(FlightForecast::encode(rows,h,&e)==2 && rows[0].flags&2 && rows[0].spread==32767);
    assert(FlightForecast::encode(rows,h,nullptr)==1 && !rows[0].run && !(rows[0].flags&4));
    e.axes.trace=nullptr;
    assert(FlightForecast::encode(rows,h,&e)==1 && !rows[0].run && rows[0].flags&128);
    FlightForecast timer;timer.saved=1;timer.last=UINT32_MAX-100;
    assert(!timer.due(timer.last+14999) && timer.due(timer.last+15000));
}
