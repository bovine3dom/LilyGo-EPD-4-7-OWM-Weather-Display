// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/flight_mask.hpp"
#include "../firmware/atlas_pro/src/gps_replay.h"
#include "../firmware/atlas_pro/src/ride_fix.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
using namespace ridebook::mask;
static std::vector<uint8_t> bytes(const char* path){std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
struct Leg {ridebook::RunKey key;ridebook::RunPlan q;unsigned to;int dir;float cruise;};
static Leg choose(const ridebook::Timetable& tt,int dir){
    for(int i=0;*tt.label(i);++i){ridebook::RunKey k{i,20261212};auto q=tt.plan(k);
        for(unsigned j=1;j+1<q.n;++j){float d=dir*(q.stop(j).chain-q.stop(j-1).chain);auto dt=q.arr(j)-q.dep(j-1);
            if(d>1500 && dt>=135 && d/dt>5 && !((q.flags(j-1)|q.flags(j))&3) && !(q.flags(j)&4)){
                auto leg=q.profile(j-1);
                if(leg.first<=60 && leg.brakeAt>=90)return {k,q,j,dir,leg.goal};
            }}}
    assert(false);return {};
}
static void check(Maps& m,int line,int dir){
    auto t=m.table(line);assert(t);auto l=choose(*t,dir);auto a=l.q.stop(l.to-1),b=l.q.stop(l.to);
    uint32_t utc=l.q.dep(l.to-1)+60,tick=UINT32_MAX-9000;
    auto fix=[&](unsigned dt,float chain,float speed){auto pose=m.pose(line,chain,dir);FlightRow r;
        r.kind=1;r.boot=17;r.ms=tick+dt*1000;r.utc=utc+dt;r.line=line;r.flags=16;r.run=l.key.run;r.date=l.key.date;
        r.x=std::lround(pose.p.x);r.y=std::lround(pose.p.y);r.chain=std::lround(chain);r.speed=std::lround(speed*10);r.sigma=6;
        r.course=(int(std::lround(std::atan2(pose.d.x,pose.d.y)*57.29578))+360)%360;return r;};
    float start=a.chain+dir*l.q.profile(l.to-1).at(60).metres;
    auto entry=fix(0,start,l.cruise),exit=fix(30,start+dir*30*l.cruise,l.cruise);
    Replay clean(m),changed(m);clean.row(entry);changed.row(entry);
    // These samples and a rider correction occur inside the mask. Only the return coordinates can affect its error.
    for(int sec=3;sec<30;sec+=3){auto normal=fix(sec,entry.chain+dir*l.cruise*sec,l.cruise);clean.row(normal);
        normal.flags=0;normal.chain=-1;normal.line=-1;normal.run=65535;normal.x+=4000;changed.row(normal);}
    auto manual=entry;manual.kind=4;manual.flags=1;manual.ms+=29000;changed.row(manual);
    clean.row(exit);auto unassigned=exit;unassigned.run=65535;unassigned.line=-1;unassigned.chain=-1;unassigned.flags=0;changed.row(unassigned);
    auto& x=clean.scores[0];auto& y=changed.scores[0];assert(x.returns==1 && x.service.size()==1 && x.service[0]<5 && x.railHold[0]>100);
    assert(y.service==x.service && y.cruise==x.cruise && y.matchedService==x.service && !y.manual);
    Replay diverted(m);diverted.row(entry);unassigned.x+=1000;diverted.row(unassigned);assert(diverted.scores[0].service[0]>990);
    Replay restriction(m);restriction.row(entry);auto surprise=entry;surprise.ms=exit.ms;surprise.utc=exit.utc;surprise.speed=0;
    restriction.row(surprise);assert(restriction.scores[0].railHold[0]<2 && restriction.scores[0].service[0]>100);
    // A scheduled platform dwell beats a constant last speed that continues along the rail past that platform.
    utc=l.q.arr(l.to)-14;auto platformEntry=fix(0,b.chain-dir*69,9.8f);platformEntry.flags|=1;auto stop=fix(30,b.chain,0);
    Replay platform(m);platform.row(platformEntry);platform.row(stop);auto& at=platform.scores[0];
    assert(at.manual==1 && at.service.size()==1 && at.service[0]<2 && at.railHold[0]>30 && at.cruise[0]>100);
    for(unsigned mode=0;mode<5;++mode){Replay z(m);z.row(entry);auto r=exit;
        if(mode==0)z.bad();
        if(mode==1){auto reset=entry;reset.kind=5;z.row(reset);}
        if(mode==2)++r.boot;
        if(mode==3)r.utc+=600;
        if(mode==4){r.utc+=4;r.ms+=4000;}
        z.row(r);z.finish();auto& s=z.scores[0];assert(!s.returns && s.starts==2 && s.end==1 && (mode==4?s.missing:s.boundary)==1);}
    Replay sparse(m);sparse.row(entry);auto late=exit;late.ms+=3000;late.utc+=3;sparse.row(late);assert(sparse.scores[0].returns==1);
    Replay none(m);entry.run=65535;none.row(entry);none.row(exit);assert(none.scores[0].returns==1 && none.scores[0].rawHold.size()==1 && none.scores[0].service.empty());
}
static void walensee(Maps& m,const std::vector<uint8_t>& trace,const std::vector<uint8_t>& stationData){
    badge::GpsReplay rx;badge::Nmea parser;badge::FixBatch batch;badge::EpochTicks ticks;ridebook::RideSession trip;
    ridebook::StationPlaces places;assert(places.begin(stationData.data(),stationData.size()) && rx.open(trace.data(),trace.size()));
    auto& tt=*m.table(-1);Replay trial(m);uint32_t logAt=0;rx.start(1000);
    for(uint32_t now=1000;!rx.ended(now);now+=1000){rx.poll(now,parser,batch);
        batch.deliver(now,ticks,[&](const badge::NavFix& f,uint32_t tick){float a=f.course*.01745329252f;
            field::V u{std::sin(a),std::cos(a)},p=m.book.project(f.lon,f.lat);auto loc=badge::pilotLocation(m.book,f,p,u);
            auto fix=badge::rideReading(f,tick,p,loc,-1);if(!logAt || tick-logAt>=2500){logAt=tick;FlightRow r;
                r.kind=1;r.ms=tick;r.utc=fix.utc;r.x=std::lround(p.x);r.y=std::lround(p.y);r.chain=std::lround(loc.s);
                r.speed=std::lround(10*f.speed);r.course=int(std::lround(f.course))%360;r.sigma=std::lround(f.sigma);
                auto k=trip.displayTrain();r.run=k.run<0?65535:k.run;r.date=k.date;r.flags=(fix.aligned?16:0)|(trip.service.confirmed?2:0);trial.row(r);}
            uint32_t last=trip.events.n?trip.events.items[trip.events.n-1].utc:0;fix.record(tt,trip,-1,&places);
            for(unsigned i=0;i<trip.events.n;++i){auto e=trip.events.items[i];if(e.utc>last){FlightRow r;r.kind=6;r.ms=tick;r.utc=e.utc;
                r.station=e.station;r.flags=e.departure?16:0;trial.row(r);}}});trip.idle(now);}
    trial.finish();assert(trial.fixes>400 && trip.service.confirmed);
    auto med=[](auto a){assert(!a.empty());std::sort(a.begin(),a.end());return std::lround(.5f*(a[a.size()/2]+a[(a.size()-1)/2]));};
    for(unsigned j=0;j<3;++j){auto& s=trial.scores[j];assert(!s.manual && s.service.size()>=2 && s.cruise.size()==s.service.size());
        std::cout<<"Walensee synthetic "<<Replay::H[j]<<" s ("<<s.service.size()<<" paired windows): median GPS error in metres, service "
                 <<med(s.service)<<", fixed rail "<<med(s.railHold)<<", constant last speed "<<med(s.cruise)<<".\n";}
}
int main(int argc,char** argv){assert(argc==5);auto travel=bytes(argv[1]),year=bytes(argv[2]);badge::Book book;badge::FieldTrips lines;
    assert(book.begin() && lines.begin(travel.data(),travel.size()));Maps m(lines,book,year.data(),year.size());int tested=0;
    for(int i=-1;i<int(lines.count());++i){std::string title=lines.title(i);
        if(i>=0 && title!="Pr\xe4ttigau" && title!="Davos south" && title!="Albula")continue;
        for(int dir:{-1,1}){check(m,i,dir);++tested;}}
    assert(tested==8);walensee(m,bytes(argv[3]),bytes(argv[4]));std::cout<<"Eight dated route/direction tests: frozen predictions, raw off-route returns, scheduled dwell, unscheduled stand, UTC and tick boundaries.\n";
}
