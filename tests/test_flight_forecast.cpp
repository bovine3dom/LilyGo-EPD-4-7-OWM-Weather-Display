// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/flight_forecast.h"
#include <cassert>
#include <cstdio>
using namespace badge;

struct Queue {
    static constexpr unsigned ForecastRoom=144;
    unsigned pending=0,deferred=0;bool live=false;
    FlightRow data[FlightForecast::Rows];
    bool verified()const{return live;}
    template<class Build> bool forecast(unsigned n,Build build){
        return live && pending+n<=192+ForecastRoom && build(data)>0;
    }
};

// Two simultaneous station dwells at the same chainage on separate routes.
// A forecast that uses the first route's platforms twice collapses to zero.
int main(int argc,char**){
    FlightRow h,rows[FlightForecast::Rows];
    h.boot=901;h.ms=15000;h.utc=1797000000;h.tod=350;h.age=130000;h.line=2;
    h.station=71234;h.date=20798;h.chain=(1<<26)+91234;h.prior=20799;h.candidates=2;
    h.flags=16;
    ridebook::PositionDensity law;
    if(argc==4){
        // All six service clocks have both phases. Include a station
        // marginal and make a non-leading slot own the marker.
        for(unsigned i=0;i<12;++i)law.add({int(100+i/2),20801},100,40,1,false,i%2);
        ridebook::RailEstimate estimate;estimate.point={true,true,law.median(),0,1};
        MapEstimate e;
        assert(e.service(estimate,&law,true,false,true,[](float,int,float,field::State){return field::Pose{};}));
        e.axes.dated=6;h.line=6;
        e.axes.trace=[](const void*,field::Axis a,float s,float*){
            return field::Pose{{s,float(10*a.id)},{1,0},0,a.id,field::Tracked};
        };
        for(unsigned i=0;i<6;++i){
            unsigned slot=(i+4)%6;
            e.axes.routes[slot].key={int(100+slot),20801};
            e.axes.origin[2*i]=e.axes.origin[2*i+1]={int(slot),1,0};
        }
        e.includeArea(law,{60,80},50,.1f,.9f);
        auto n=FlightForecast::encode(rows,h,&e);
        assert(rows[0].run>192 && rows[0].course==4 && rows[n-1].flags==2 && rows[n-1].listed==4);
        for(unsigned i=0;i<n;++i){
            rows[i].crc=ridebook::record_crc((uint8_t*)&rows[i],76);
            assert(std::fwrite(rows+i,sizeof(FlightRow),1,stdout)==1);
        }
        return 0;
    }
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
        assert(n>1 && rows[0].sigma==8 && rows[0].course==255 && rows[0].run==14);
        for(unsigned i=0;i<n;++i){
            rows[i].crc=ridebook::record_crc((uint8_t*)&rows[i],76);
            assert(std::fwrite(rows+i,sizeof(FlightRow),1,stdout)==1);
        }
        return 0;
    }
    if(argc>1){
        MapEstimate walk;walk.station(law,{0,0},30,40);h.line=-1;
        auto n=FlightForecast::encode(rows,h,&walk);
        assert(n==4 && rows[0].run==12 && rows[0].sigma==6);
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
    e.axes.dated=2;e.axes.routes[1].tracks={alt,alt+31};e.axes.origin[0].id=0;e.axes.origin[1].id=1;
    FlightEnergy live;FlightRow sample;live.start(sample,e,{0,0},5,[](float){return field::V{};});
    while(!live.step()){}
    assert(live.row.speed==4 && live.row.y==625);
    auto n=FlightForecast::encode(rows,h,&e);
    assert(n==2 && rows[0].run==4 && rows[1].listed==4);
    for(unsigned i=0;i<n;++i){
        rows[i].crc=ridebook::record_crc((uint8_t*)&rows[i],76);
        assert(std::fwrite(rows+i,sizeof(FlightRow),1,stdout)==1);
    }
    Queue media;FlightForecast log;
    log.record(media,h,&e);media.live=true;media.pending=243;
    log.record(media,h,&e);media.pending=190;media.deferred=1;
    h.ms+=30000;log.record(media,h,&e);
    auto& head=media.data[0];
    assert(log.saved==1 && log.pressure==1 && log.unavailable==1 && log.busy==2);
    assert(head.ms==h.ms && head.listed==254 && uint8_t(head.quality)==190 && !head.signal);
    assert(head.good==1 && head.used==1 && head.fourth==1);
    log.record(media,h,&e);assert(!head.good && !head.used && !head.fourth);
    law.partial=true;law.omittedMass=.5f;
    assert(FlightForecast::encode(rows,h,&e)==2 && rows[0].flags&2 && rows[0].spread==32767);
    assert(FlightForecast::encode(rows,h,nullptr)==1 && !rows[0].run && !(rows[0].flags&4));
    e.axes.trace=nullptr;
    assert(FlightForecast::encode(rows,h,&e)==1 && !rows[0].run && rows[0].flags&128);
    FlightForecast timer;timer.saved=1;timer.last=UINT32_MAX-100;
    assert(!timer.due(timer.last+14999) && timer.due(timer.last+15000));
}
