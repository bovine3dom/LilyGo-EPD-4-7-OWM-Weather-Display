// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/gps_replay.h"
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../firmware/atlas_pro/src/ride_fix.h"
#include "../firmware/atlas_pro/src/trip_strip.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
using namespace badge;
static std::vector<uint8_t> file(const char* path){std::ifstream s(path,std::ios::binary);assert(s);return {std::istreambuf_iterator<char>(s),{}};}
int main(int argc,char** argv){
    assert(argc==6);auto trace=file(argv[1]),year=file(argv[2]),stations=file(argv[3]);Book map;assert(map.begin());
    assert(!map.diagnostic("PRT2").len && !map.diagnostic("IMGS").len);uint8_t dummy=0;assert(!map.load(0,&dummy));
    auto embedded=map.replayTrace();assert(embedded.p && embedded.len==trace.size() && !memcmp(embedded.p,trace.data(),trace.size()));
    GpsReplay rx;assert(!rx.open(embedded.p,embedded.len-1));assert(rx.open(embedded.p,embedded.len));
    ridebook::Timetable tt;ridebook::StationPlaces places;assert(tt.load(year.data(),year.size()) && places.begin(stations.data(),stations.size()));
    auto travel=file(argv[4]),speeds=file(argv[5]);FieldTrips fields;
    assert(fields.begin(travel.data(),travel.size()));
    assert(fields.loadLimits(speeds.data(),speeds.size(),ridebook::record_crc(travel.data(),travel.size()),map.diagnostic("PATH")));
    tt.limits=fields.limits(-1);assert(tt.limits);
    ridebook::RideSession trip;Nmea nmea;FixBatch batch;EpochTicks ticks;RideEpochs epochs;TripStrip strip;field::Tracker<Book> filter(map);
    uint32_t first=2123;rx.start(first);int n=0,stops=0,earliest=-1,guess=-1,confirmed=-1,missing=0,dwell=0;bool tunnelPicker=false,delayed=false,measured=false;float coasting=0;field::V last{};
    auto record=[&](RideReading r){r.record(tt,trip,-1,&places);};int seconds=val<uint32_t>(trace.data()+8);
    for(int t=0;t<seconds;++t){uint32_t now=first+1000*t;assert(!rx.ended(now));rx.poll(now,nmea,batch);bool got=false;
        batch.deliver(now,ticks,[&](const NavFix& f,uint32_t tick){assert(!got && f.unixSeconds==rx.utc(now) && f.hasSpeed && f.hasCourse && f.hasPrecision);
            ++n;got=true;float angle=f.course*.01745329252f;field::V u{sinf(angle),cosf(angle)},p=map.project(f.lon,f.lat);
            filter.update({tick*.001f,p,u*f.speed,f.sigma,true,f.speed});auto loc=pilotLocation(map,f,p,u);
            epochs.push(rideReading(f,tick,p,loc,-1),record);
        });
        epochs.drain(now,record);trip.idle(epochs.observedThrough(now));auto pose=filter.predict(now*.001f);
        if(t==112)last=pose.p;
        if(t==132){coasting=field::norm(pose.p-last);tunnelPicker=trip.choices(tt,now).service.candidates>0;}
        if(!got)++missing;
        if(t>=113 && t<134)assert(!got);
        if(trip.service.guess.run>=0 && std::string(tt.label(trip.service.guess.run)).find("12341")!=std::string::npos && guess<0)guess=t;
        auto run=trip.service.run;if(run>=0 && std::string(tt.label(run)).find("12341")!=std::string::npos && earliest<0)earliest=t;
        if(trip.service.confirmed && confirmed<0)confirmed=t;
        ridebook::Visit open;if(trip.meter.current_stop(open) && std::string(tt.name(open.station))=="Murg")dwell=std::max(dwell,int(open.observed_ms()/1000));
        ridebook::Event e;int sec;if(trip.lastComparison(tt,e,sec) && sec>=100 && sec<=145)measured=true;
        char line[66];strip.format(line,trip,tt,now);if(strstr(line,"late"))delayed=true;
        if(int(trip.meter.visit_count)>stops){stops=trip.meter.visit_count;auto v=trip.meter.visits[stops-1];std::cout<<tt.name(v.station)<<": "<<v.observed_ms()/1000<<" s\n";}
    }
    std::cout<<seconds<<" s, "<<n<<" fixes, "<<missing<<" missing, Murg dwell "<<dwell<<" s, coast "<<coasting<<" m, correct guess @"<<guess<<" s, unique match @"<<earliest<<" s, confirmed @"<<confirmed<<" s, final candidates="<<trip.service.candidates<<" confirmed="<<trip.service.confirmed<<" label="<<tt.label(trip.service.run)<<std::endl;
    assert(rx.ended(first+seconds*1000u) && n+missing==seconds && nmea.bad==0 && nmea.fixes==unsigned(n));
    assert(dwell>=20 && stops>=4 && coasting>100 && tunnelPicker && measured && delayed && (guess>=0 || earliest>=0));
    assert(earliest>=0 && earliest<=180 && confirmed>=earliest && trip.service.candidates==1 && trip.service.confirmed);
    // The delayed local service is identified from observations, with the picker left on automatic.
    auto best=trip.service.guess.run>=0?trip.service.guess.run:trip.service.run;
    assert(best>=0 && std::string(tt.label(best)).find("12341")!=std::string::npos);
    rx.stop();assert(!rx.active());Nmea fresh;rx.poll(first,fresh,batch);assert(fresh.bytes==0);
    rx.start(UINT32_MAX-200);rx.poll(UINT32_MAX-200,fresh,batch);rx.poll(799,fresh,batch);assert(fresh.rmc==2);
}
