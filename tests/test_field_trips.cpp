// SPDX-License-Identifier: GPL-3.0-only
// Run the firmware's decoder, station selector, timetable lookup and tunnel prior on the field pack.
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../firmware/atlas_pro/src/line_motion.h"
#include "../firmware/atlas_pro/src/trip_strip.h"
#include "../tools/ridebook/rail_fusion.hpp"
#include "../tools/ridebook/through_selection.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
using namespace ridebook;
using namespace badge;
static std::vector<uint8_t> file(const char* p){
    std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};
}
int main(int argc,char** argv){
    assert(argc==3);auto blob=file(argv[1]),year=file(argv[2]);Book book;assert(book.begin());
    FieldTrips fields;assert(!fields.begin(blob.data(),blob.size()-10) && !fields.count());
    assert(fields.begin(blob.data(),blob.size()) && fields.count());
    Timetable tt;int coast=-1,milano=-1;
    for(unsigned i=0;i<fields.count();++i){
        assert(fields.open(i,tt,year.data(),year.size()));assert(tt.stations>=2 && tt.tag && tt.published(1797156000));
        for(unsigned j=0;j<tt.stations;++j){auto a=tt.anchors[j];assert(fields.station(a.id));
            auto at=fields.on(i,{a.east,a.north},{},0,0,410);assert(at.line==int(i));
            auto p=fields.pose(i,a.chain,1,20,field::Coasting);assert(field::norm(p.p-field::V{a.east,a.north})<410);}
        if(!std::strcmp(fields.title(i),"Ponente"))coast=i;
        if(!std::strcmp(fields.title(i),"Milano"))milano=i;
    }
    assert(coast>=0 && milano>=0 && fields.open(milano,tt,nullptr,0));
    // A missed fix on the Gotthard used to load Zürich–Chur and discard the service evidence.
    Location absent;OnLine missing;Location onPilot{600,1,0};
    for(int count=0;count<20;++count)assert(observedLine(coast,absent,missing,missing)==coast);
    assert(observedLine(coast,onPilot,missing,missing)==-1 && observedLine(-1,absent,missing,missing)==-1);
    assert(observedLine(coast,absent,missing,{milano,{300,1,25},25})==milano);
    assert(observedLine(coast,absent,{coast,{600,1,100},100},{milano,{400,1,80},80})==coast);
    unsigned ec13=0;
    for(int i=0;*tt.label(i);++i)if(std::string(tt.label(i))=="EC 13"){
        auto r=tt.plan({i,20261213});if(!r.n)continue;
        ++ec13;assert(r.n==3 && r.stop(0).id==8505307 && r.stop(1).id==8301307 && r.stop(2).id==8301700);
        assert(r.clock(r.dep(0))==10*3600+2*60 && r.clock(r.dep(1))==10*3600+10*60);
        auto p=r.at({uint32_t((r.dep(1)+r.arr(2))/2+120),r.stop(1).chain+r.profile(1).at((r.arr(2)-r.dep(1))*.5f).metres,1});
        assert(p.phase==Phase::Between && p.toward==8301700 && p.nextClock==10*3600+51*60 && std::abs(p.seconds-120)<=1);
    }
    assert(ec13==1);
    struct Site{double lon,lat;};Site sites[]={{8.3102,47.0502},{8.4025,46.8195},{8.5494,47.0490},{9.8204,46.7914},{9.2044,45.4862},
        {8.9209,44.4162},{8.470,44.3096},{7.7840193,43.826132},{7.6096,43.7925},{7.2622,43.7047}};
    for(auto site:sites){auto raw=book.project(site.lon,site.lat);int found=0;
        for(unsigned i=0;i<fields.count();++i)found+=fields.on(i,raw,{},0,0,360).line>=0;
        assert(found);}
    auto platform=book.project(7.7840193,43.826132);
    assert(fields.nearest(platform,{},0).line==coast);
    assert(fields.open(coast,tt,nullptr,0));RunKey key;RunPlan q;unsigned san=0;
    for(int i=0;*tt.label(i);++i)if(std::string(tt.label(i))=="IC 633"){
        auto k=RunKey{i,20261213};auto r=tt.plan(k);
        if(r.n<3 || std::string(tt.name(r.stop(0).id))!="Genova Piazza Principe" ||
            std::string(tt.name(r.stop(r.n-1).id))!="Ventimiglia")continue;
        for(unsigned j=1;j+1<r.n;++j)if(std::string(tt.name(r.stop(j).id))=="Sanremo"){key=k;q=r;san=j;}
    }
    assert(san && q.clock(q.dep(0))==32280 && q.clock(q.arr(q.n-1))==39840);
    unsigned prev=san-1;float span=q.stop(san).chain-q.stop(prev).chain;int dir=span>0?1:-1;
    auto approach=q.profile(prev);
    auto sample=approach.at(approach.duration-45);
    float mean=sample.mps,chain=q.stop(prev).chain+dir*sample.metres;
    uint32_t utc=q.arr(san)-45+120,tick=900;
    auto pose=fields.pose(coast,chain,dir,mean,field::Tracked);
    auto fix=fields.on(coast,pose.p,pose.d,mean,0);
    assert(fix.line==coast && fix.loc.dir==dir && std::abs(fix.loc.s-chain)<3);
    RideSession ride;ride.fix(tt,tick,utc,mean*3.6f,fix.loc.s,pose.p.x,pose.p.y,6,dir);
    assert(ride.choices(tt,tick,{},key).includes && ride.useTrain(tt,key,tick));
    assert(std::abs(ride.progress(tt,tick).seconds-120)<=1);
    // Sleep between measured fixes on a train with no timetable selection.
    LineMotion moving;moving.observe(coast,chain,fix.loc.lateral2,dir,mean,true,tick);
    auto sleeping=ride;sleeping.selected={};sleeping.pause(tick+1000);sleeping.wake(tick+5000,4000);
    for(unsigned ms:{5000u,9000u,40000u}){
        auto c=moving.predict(coast,tick+ms,fields.length(coast));
        assert(c.ok && std::abs(c.chain-(chain+dir*mean*.001f*ms))<1 && c.speed>0);
        auto p=fields.pose(coast,c.chain,c.dir,c.speed,field::Coasting);
        assert(field::norm(p.p-pose.p)>50 && sleeping.meter.visit_count==0 && !sleeping.freshPosition(tick+ms).utc);
    }
    // A real stopped fix, a change of line, an endpoint and tick rollover.
    moving.observe(coast,chain,0,0,0,true,tick+45000);assert(moving.predict(coast,tick+70000,fields.length(coast)).speed==0);
    assert(!moving.predict(coast+1,tick+70000,fields.length(coast)).ok);
    moving={};moving.observe(coast,100,0,-1,20,true,UINT32_MAX-999);
    assert(moving.predict(coast,0,300).chain==80 && moving.predict(coast,10000,300).chain==0 && !moving.predict(coast,10000,300).speed);
    moving.observe(coast,-1,INFINITY,0,20,true,10001);assert(!moving.predict(coast,10010,300).ok);
    auto elapsed=ride.meter.elapsed_ms;auto visits=ride.meter.visit_count;TunnelAnchor a{ride.position,tick,0,0,mean};
    auto inside=forecast(q,a,tick+50000);
    assert(inside.ok && inside.platform && std::abs(inside.chain-q.stop(san).chain)<1);
    assert(field::norm(fields.pose(coast,inside.chain,dir,0,field::Coasting).p-platform)<25);
    ride.idle(tick+300000);assert(ride.choices(tt,tick+300000,{},key).includes && ride.meter.visit_count==visits);
    assert(ride.meter.elapsed_ms>elapsed && ride.meter.missing_ms()>=300000);
    // An hour late on the coast. A fix of 100 km/h five minutes ago cannot carry us through Sanremo.
    RailFusion bank;RideSession late;late.started=true;late.selected=key;late.lastUtc=uint32_t(q.arr(san)-240+3600);
    late.events.add({q.stop(prev).id,uint32_t(q.dep(prev)+3600),true});
    TunnelAnchor fast{{late.lastUtc,q.stop(prev).chain+dir*approach.at(approach.duration-240).metres,dir,0},tick,0,0,100/3.6f};
    auto five=bank.at(tt,late,fast,tick+300000);assert(five.point.ok && five.point.platform && five.speedKnown && five.point.speed==0 &&
        std::abs(five.point.delay-3600)<=2 && late.meter.visit_count==0);
    auto peek=bank.ahead(tt,late,fast,tick+300000,120000);auto still=bank.at(tt,late,fast,tick+300000);
    assert(peek.ok && !peek.platform && fabsf(peek.chain-five.point.chain)>10 && still.point.chain==five.point.chain &&
        still.positionSpread==five.positionSpread && late.meter.visit_count==0 && late.lastUtc==fast.fix.utc);
    int d=q.stop(1).chain>q.stop(0).chain?1:-1;
    auto first=q.profile(0);auto firstSpeed=first.goal;
    TunnelAnchor early{{uint32_t(q.dep(0)+3600+90),q.stop(0).chain+d*first.at(90).metres,d,0},tick,0,0,100/3.6f};
    late.events={};late.events.add({q.stop(0).id,uint32_t(q.dep(0)+3600),true});late.lastUtc=early.fix.utc;
    auto half=bank.at(tt,late,early,tick+1800000);auto hour=bank.at(tt,late,early,tick+3600000);
    assert(half.point.ok && hour.point.ok && fabsf(hour.point.chain-half.point.chain)>10000);
    // Timing history stays an hour late. The initial Doppler residual changes the projected
    // arrival by the integral of its 30 s ramp; later running legs keep their published duration.
    float gained=(early.mps-firstSpeed)*LegSpeed::Fast*.5f/firstSpeed;
    assert(hour.clockSpread>half.clockSpread && hour.clockSpread>=60 && fabsf(hour.measuredLag-3600)<=2);
    assert(fabsf(hour.point.delay-(3600-gained))<=2);
    // A real zero speed far from a station has a short lifetime too. The schedule remains informative.
    auto held=early;held.mps=0;RailFusion stopModel;auto justStopped=stopModel.at(tt,late,held,tick);
    auto delayed=stopModel.at(tt,late,held,tick+60000),released=stopModel.at(tt,late,held,tick+330000);
    assert(justStopped.point.ok && justStopped.point.speed==0 && !delayed.speedKnown && released.point.speed>5);
    assert(held.fix.chain==early.fix.chain && late.meter.visit_count==0 && released.point.delay>3600);
    auto stale=moving;stale.observe(coast,chain,0,dir,22.5f,true,tick+70000);
    auto old=stale.predict(coast,tick+70000+3211000,fields.length(coast));
    assert(old.ok && !old.speedKnown && fabsf(old.chain-chain)<=22.5f*field::UnassistedSeconds+1);
    std::printf("Coastal +60m replay: Sanremo %.0f km/h predicted; +1h delay %d s, timing spread %.0f s; unassisted speed unknown.\n",
                five.point.speed*3.6f,hour.point.delay,hour.clockSpread);
    // Real IR26 2319, 11 December: Göschenen 12:50/12:51, Airolo 13:01/13:02.
    int mountain=-1;for(unsigned i=0;i<fields.count();++i)if(std::string(fields.title(i))=="Gotthard mountain")mountain=int(i);
    assert(fields.open(mountain,tt,nullptr,0));RunKey ir;RunPlan irPlan;unsigned station=0;
    for(int i=0;*tt.label(i);++i)if(std::string(tt.label(i))=="IR26 2319"){auto k=RunKey{i,20261211};auto r=tt.plan(k);
        for(unsigned j=1;j+1<r.n;++j)if(std::string(tt.name(r.stop(j).id))=="Airolo"){ir=k;irPlan=r;station=j;}}
    assert(ir.run>=0 && irPlan.dep(station)-irPlan.arr(station)==60);
    RideSession test;test.selected=ir;int direction=irPlan.stop(station).chain>irPlan.stop(station-1).chain?1:-1;
    auto origin=irPlan.stop(station-1);
    TunnelAnchor entrance{{uint32_t(irPlan.dep(station-1)),origin.chain,direction,0},123,origin.id,unsigned(dwell(irPlan,station-1)),0};
    auto minutes=[&](unsigned seconds){return scheduleCoast(tt,test,entrance,123+1000*seconds);};
    assert(!minutes(599).platform && minutes(601).atStation==irPlan.stop(station).id && minutes(659).speed==0 &&
           !minutes(661).platform && test.meter.visit_count==0 && !test.events.n);
    // A real pin follows IR26 across the field-table boundary at Bellinzona. The run keys change.
    ThroughSelection pin;StationPlaces aliases;pin.take(tt,ir,aliases);assert(pin.n);
    for(unsigned j=0;j<fields.count();++j)if(std::string(fields.title(j))=="Locarno"){
        assert(fields.open(j,tt,nullptr,0));RunKey next;for(int i=0;*tt.label(i);++i)if(std::string(tt.label(i))=="IR26 2319" && tt.plan({i,20261211}).n)next={i,20261211};
        assert(next.run>=0);auto q=tt.plan(next);Position obs{uint32_t((q.dep(0)+q.arr(1))/2),(q.stop(0).chain+q.stop(1).chain)*.5f,q.stop(1).chain>q.stop(0).chain?1:-1};
        assert(sameRun(pin.on(tt,obs,aliases),next));obs.dir=-obs.dir;assert(pin.on(tt,obs,aliases).run<0);
        obs.dir=-obs.dir;for(unsigned k=0;k<pin.n;++k)++pin.calls[k].arr;assert(pin.on(tt,obs,aliases).run<0);}
    assert(fields.open(-1,tt,year.data(),year.size()));ride.changeLine();assert(ride.started && ride.meter.visit_count==visits &&
        ride.selected.run<0 && !ride.pickerPosition(tick+300000).utc);
    std::cout<<fields.count()<<" firmware tables; EC 13 south of Como: Milano 10:51, 2 min late. "
        <<"IC 633 in the Sanremo tunnel: 2 min late, predicted stop, zero invented dwell.\n";
}
