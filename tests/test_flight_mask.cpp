// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/flight_energy.hpp"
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
static void signals(){
    using namespace ridebook;
    // A forward heading at 120 m on one line, a backward one on the pilot.
    uint8_t bytes[]={'F','S','G','1',0,0,0,0,8,0,0,0,9,0,0,0,2,0,0,0,1,0,2,0,24,0,25,0};
    uint32_t crc=record_crc(bytes+8,sizeof(bytes)-8);memcpy(bytes+4,&crc,4);
    RailSignals sheet;
    assert(!sheet.open(bytes,sizeof(bytes),7,9,1));
    assert(!sheet.open(bytes,sizeof(bytes),8,8,1));
    assert(sheet.open(bytes,sizeof(bytes),8,9,1));
    float hit=sheet.at(0).proximity(0,1,2,6);
    assert(hit>.99f && sheet.at(0).proximity(240,-1,2,6)==0);
    assert(sheet.at(-1).proximity(240,-1,2,6)==hit && sheet.at(1).count==0);
    assert(sheet.at(0).proximity(0,1,2,200)<.5f);
    TrafficLaw plain,near;
    plain.fit({},123,3,22);near.fit({},123,3,22,hit);
    assert(near.slow>plain.slow && near.held>plain.held && near.slow<1);
    bytes[24]^=1;assert(!sheet.open(bytes,sizeof(bytes),8,9,1) && !sheet.at(0).count);
}
static void meetIndex(Maps& maps,int line,Leg leg){
    using namespace ridebook;
    std::vector<uint8_t> data{'M','E','T','1',0,0,0,0,7,0,0,0,9,0,0,0,
        uint8_t(line),uint8_t(leg.key.run),uint8_t(leg.key.run>>8)};
    for(int i=0;i<4;++i)data.push_back(uint8_t(leg.key.date>>(8*i)));
    data.push_back(uint8_t(leg.q.n-1));
    data.resize(data.size()+leg.q.n-1,127);
    MeetIndex index;
    auto open=[&](){
        uint32_t crc=record_crc(data.data()+8,data.size()-8);
        memcpy(data.data()+4,&crc,4);
        return index.open(data.data(),data.size(),7,9,maps);
    };
    assert(open());
    auto service=index.at(line,leg.key);
    assert(service && service->legs==leg.q.n-1 && service->exposure[0]==127 && service->tag==maps.table(line)->tag);
    assert(!index.at(-1,leg.key) && !index.at(line,{leg.key.run,leg.key.date+1}));
    for(unsigned i:{4,8,12}){
        data[i]^=1;
        assert(!index.open(data.data(),data.size(),7,9,maps) && !index.at(line,leg.key));
        data[i]^=1;
    }
    assert(!index.open(data.data(),data.size(),8,9,maps));
    assert(!index.open(data.data(),data.size(),7,8,maps));
    auto duplicate=data;
    data.insert(data.end(),duplicate.begin()+16,duplicate.end());
    assert(!open() && !index.at(line,leg.key));
    data=duplicate;data.pop_back();assert(!open());
    --data[23];assert(!open());
    data=duplicate;data[3]='2';
    assert(!open() && !index.timed);
    data.resize(24+8*(leg.q.n-1),0);
    data.back()=240; // A stored peak must match the thirteen samples.
    assert(!open());
    data.back()=255;
    assert(open() && index.timed);
    assert(index.at(line,leg.key)->timing==data.data()+24+leg.q.n-1);
    data[3]='3';
    assert(!open() && !index.timed);
    // Forecast from the approach. Score two possible returns after the
    // scheduled dwell. Both forecasts must have identical prior spreads.
    data[3]='2';
    auto profile=data.data()+24+leg.q.n-1+7*leg.to;
    profile[2]=240;profile[3]=255;profile[6]=240;
    assert(open());
    RailPortals empty;
    auto& q=leg.q;auto to=leg.to;
    auto run=q.profile(to-1);
    auto at=run.at(run.duration-20);
    float start=q.stop(to-1).chain+leg.dir*at.metres;
    float stop=q.stop(to).chain;
    auto row=[&](uint32_t seconds,float chain,float speed){
        FlightRow r;
        auto pose=maps.pose(line,chain,leg.dir);
        r.kind=1;r.line=line;r.flags=17;r.boot=7;r.run=leg.key.run;r.date=leg.key.date;
        r.ms=seconds*1000;r.utc=uint32_t(q.arr(to)-20+1800+seconds);
        r.x=std::lround(pose.p.x);r.y=std::lround(pose.p.y);r.chain=std::lround(chain);
        r.speed=std::lround(10*speed);r.sigma=6;r.course=-1;return r;
    };
    auto forecast=[&](float chain){
        Calibration trial(maps,empty);
        assert(trial.meets.open(data.data(),data.size(),7,9,maps));
        trial.row(row(0,start,at.mps));
        trial.row(row(80+dwell(q,to),chain,0));
        assert(trial.gaps.pairs.size()==1);
        return trial.gaps.pairs.front();
    };
    auto held=forecast(stop);
    auto clear=forecast(stop+leg.dir*q.profile(to).at(60).metres);
    for(unsigned j=0;j<std::size(trials);++j)if(trials[j].meetings!=Meetings::Off){
        auto& late=held.score[j];
        assert(late.spread==clear.score[j].spread && late.spread>held.score[0].spread);
        assert(late.observed<held.score[0].observed);
        assert(clear.score[j].observed>clear.score[0].observed);
    }
}
static void calibration(Maps& m,FlightRow entry,FlightRow exit){
    ridebook::RailPortals map;
    using Bytes=std::vector<uint8_t>;
    // Give each test section a portal twenty seconds down the leg.
    int n=entry.line+1;
    Bytes b{'R','F','0','1',0,0,0,0,1,0,0,0,2,0,0,0,uint8_t(n),0};
    for(int i=0;i<=n;++i){b.push_back(2*i);b.push_back(0);}
    for(int i=0;i<n;++i){
        auto span=[&](float x,unsigned state){
            auto p=reinterpret_cast<const uint8_t*>(&x);
            b.insert(b.end(),p,p+4);b.push_back(state);};
        span(entry.chain+(exit.chain-entry.chain)*2.f/3,1);span(900000,2);
    }
    auto crc=ridebook::record_crc(b.data()+8,b.size()-8);memcpy(b.data()+4,&crc,4);
    if(n)assert(map.open(b.data(),b.size(),1,2,n));
    Calibration guessed(m,map);guessed.row(entry);
    entry.flags|=1;
    auto selection=entry;selection.kind=4;selection.ms+=20000;
    guessed.row(selection);guessed.row(exit);
    assert(guessed.gaps.pairs.empty() && guessed.guesses.pairs.size()==1);
    Calibration clean(m,map),weak(m,map),surprise(m,map),leak(m,map),cut(m,map);
    for(auto p:{&clean,&weak,&surprise,&leak,&cut})p->row(entry);
    auto rf=entry;rf.kind=2;rf.groups=3;rf.listed=10;rf.quality=0;rf.signal=rf.good=0;rf.tod=0;
    for(unsigned t:{15000,20000,25000,30000}){
        rf.ms=entry.ms+t;weak.row(rf);
        if(t==30000)leak.row(rf); // simultaneous reports stay outside the forecast
    }
    cut.bad();cut.row(exit);assert(cut.gaps.pairs.empty() && cut.fixed[0].cut==1);
    clean.row(exit);weak.row(exit);
    auto other=exit;other.flags=0;other.run=65535;other.chain=-1;other.line=-1;other.speed=0;
    leak.row(other);other.x+=5000;surprise.row(other);
    assert(clean.gaps.pairs.size()==1 && weak.gaps.pairs.size()==1 && leak.gaps.pairs.size()==1);
    const auto& base=clean.gaps.pairs[0];
    const auto& sky=weak.gaps.pairs[0];
    assert(base.ms==30000 && base.manual && !base.reports && !leak.gaps.pairs[0].reports);
    for(unsigned j=0;j<std::size(trials);++j)if(trials[j].gpsScale!=1)
        assert(base.score[j].spread!=base.score[0].spread);
    if(n)assert(sky.reports==3 && fabsf(sky.score[0].observed-base.score[0].observed)>.01f);
    assert(surprise.gaps.pairs.size()==1 && surprise.gaps.pairs[0].score[0].observed>4000);
    for(unsigned j=0;j<std::size(trials);++j){
        assert(base.score[j].valid() && base.score[j].observed==leak.gaps.pairs[0].score[j].observed);
        assert(base.score[j].spread==surprise.gaps.pairs[0].score[j].spread);
        assert(weak.fixed[0].pairs[0].score[j].observed==base.score[j].observed);
        if(!trials[j].radio.power)assert(sky.score[j].observed==base.score[0].observed);
    }
    if(entry.line>=0){
        auto broad=entry;broad.flags=1;broad.chain=-1;
        auto tangent=m.pose(entry.line,entry.chain).d;
        broad.x+=std::lround(120*tangent.y);broad.y-=std::lround(120*tangent.x);
        Calibration pinned(m,map),unbound(m,map),outside(m,map);
        pinned.row(broad);pinned.row(exit);
        assert(pinned.gaps.pairs.size()==1 && pinned.gaps.pairs[0].manual);
        broad.flags=0;unbound.row(broad);unbound.row(exit);assert(unbound.guesses.pairs.empty());
        broad.flags=1;broad.y+=500000;outside.row(broad);outside.row(exit);
        assert(outside.gaps.pairs.empty());
    }
    Calibration phone(m,map,true);
    EnergyReturn original,changed,repeat;
    field::V target{float(exit.x),float(exit.y)};
    assert(!phone.reference(30000,target,6,original));
    phone.row(entry);
    assert(phone.reference(30000,target,6,original));
    assert(phone.reference(30000,{target.x+5000,target.y},6,changed));
    assert(phone.reference(30000,target,6,repeat));
    assert(!phone.reference(0,target,6,repeat) && !phone.reference(30000,target,255,repeat));
    for(unsigned j=0;j<std::size(trials);++j){
        assert(original.score[j].observed==base.score[j].observed);
        assert(changed.score[j].predictiveSpread==original.score[j].predictiveSpread);
        assert(changed.markerError[j]>4000 && changed.score[j].observed>4000);
        assert(original.score[j].observed==repeat.score[j].observed);
    }
    auto rejected=entry;rejected.utc+=3;rejected.ms+=3000;rejected.sigma=255;
    phone.recorded(true);phone.row(rejected);
    assert(phone.reference(27000,target,6,repeat) && repeat.ms==30000);
    assert(original.score[0].observed==repeat.score[0].observed);
    rejected.utc+=3;rejected.ms+=3000;++rejected.run;phone.row(rejected);
    assert(!phone.reference(24000,target,6,repeat));
    phone.finish();assert(!phone.reference(30000,target,6,repeat));
    Calibration unknown(m,map);unknown.row(entry);other.sigma=255;unknown.row(other);
    assert(unknown.gaps.unsupported==1 && unknown.gaps.pairs.empty());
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
    if(line>=0)meetIndex(m,line,l);
    calibration(m,entry,exit);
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
int main(int argc,char** argv){signals();assert(argc==5);auto travel=bytes(argv[1]),year=bytes(argv[2]);badge::Book book;badge::FieldTrips lines;
    assert(book.begin() && lines.begin(travel.data(),travel.size()));Maps m(lines,book,year.data(),year.size());int tested=0;
    for(int i=-1;i<int(lines.count());++i){std::string title=lines.title(i);
        if(i>=0 && title!="Pr\xe4ttigau" && title!="Davos south" && title!="Albula")continue;
        for(int dir:{-1,1}){check(m,i,dir);++tested;}}
    assert(tested==8);walensee(m,bytes(argv[3]),bytes(argv[4]));std::cout<<"Eight dated route/direction tests: frozen predictions, raw off-route returns, scheduled dwell, unscheduled stand, UTC and tick boundaries.\n";
}
