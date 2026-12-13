// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/swiss_map.h"
#include "../firmware/atlas_pro/src/boarding_screen.h"
#include <zlib.h>
#include "../tools/ridebook/rail_fusion.hpp"
#include "../firmware/atlas_pro/src/trip_strip.h"
#include "../firmware/atlas_pro/src/ride_fix.h"
#include "../firmware/atlas_pro/src/rail_ribbon.h"
#include "../firmware/atlas_pro/src/station_lead.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
using namespace badge;
static std::vector<uint8_t> bytes(const std::string& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static ridebook::Forecast projected(const ridebook::RunPlan& q,boarding::Choice c,int64_t unixMs){
    c.utcMs=unixMs;
    return ridebook::forecastPhase(q,{},0,NAN,NAN,-1,false,0,&c);
}
static void delayChoices(){
    using namespace ridebook;
    constexpr int cuts[]={0,150,600,1350,2700,4500},centre[]={0,300,900,1800,3600};
    for(unsigned i=0;i<DelayBand::Count;++i){
        auto d=DelayBand::choose(i);
        assert(d.valid() && d.lo==cuts[i] && d.hi==cuts[i+1] && d.quantile(.5f)==centre[i]);
        assert(d.quantile(0)==d.lo && d.quantile(1)==d.hi-1);
        assert(!DelayBand::choose(i,d.hi).valid() && !DelayBand::choose(i,0,d.lo).valid());
        int prev=d.lo;
        for(int j=0;j<=MotionLaw::Cells;++j){
            float p=MotionLaw::percentile(MotionLaw::z(j));assert(p==MotionLaw::normal(j));
            int lag=d.quantile(p);assert(lag>=prev && lag<d.hi);prev=lag;
        }
    }
    auto left=DelayBand::choose(1,180,240),right=DelayBand::choose(1,420,590);
    assert(left.quantile(.5f)==210 && right.quantile(.5f)==505);
}
// Keep the real IR27 timetable. Supply synthetic measurements at the
// scheduled mean speed so a repeatable gap changes only the uncertainty.
static void ir27Gap(FieldTrips& fields,const boarding::Departure& row){
    using namespace ridebook;
    Timetable tt;assert(fields.open(row.line,tt,nullptr,0));auto q=tt.plan(row.key);
    unsigned leg=row.board;auto duration=[&](unsigned i){return q.arr(i+1)-q.dep(i);};
    for(unsigned i=leg+1;i<row.end;++i)if(duration(i)>duration(leg))leg=i;
    assert(duration(leg)>360);
    float velocity=(q.stop(leg+1).chain-q.stop(leg).chain)/duration(leg);
    int dir=velocity>0?1:-1;float mps=fabsf(velocity);
    auto pose=[&](float x,int direction,float speed,field::State state){return fields.pose(row.line,x,direction,speed,state);};
    RideSession s;RailFusion bank;
    auto sample=[&](unsigned sec){
        auto x=q.stop(leg).chain+(120+sec)*velocity;
        auto at=pose(x,dir,mps,field::Tracked);
        uint32_t t=1000+1000*sec;
        s.fix(tt,t,uint32_t(q.dep(leg)+120+sec),3.6f*mps,x,at.p.x,at.p.y,3,dir);
        assert(s.position.utc);
        return TunnelAnchor{s.position,t,0,0,mps,3};
    };
    auto a=sample(0);assert(s.useTrain(tt,row.key,a.at));
    for(unsigned gap:{0u,5u,40u,120u,121u}){
        if(gap==121)a=sample(gap);
        auto now=1000+1000*gap;auto e=bank.at(tt,s,a,now);PositionDensity law;
        bank.describe(tt,s,a,now,law);MapEstimate map;
        assert(map.service(e,&law,s.bound(),now==a.at,now!=a.at,pose) && map.visible());
        assert(law.n==1 && sameRun(law.paths[0].key,row.key) && law.total==1);
        assert(s.choices(tt,now).total==1 && law.median()==map.loc.s);
        assert(e.nearby==law.nearby(map.loc.s) && map.hollow()==(gap>=40 && gap<=120));
        printf("IR27 gap t+%us: %.1f m spread, %.3f within 25 m, %s.\n",gap,e.positionSpread,e.nearby,map.hollow()?"hollow":"solid");
    }
}
// Decode every dated link using the badge reader. Compare the compact
// suffix with the actual run fetched at handover, including passing calls.
static void allContinuations(const FieldTrips& fields){
    using namespace ridebook;
    std::vector<FieldTrips::Table> sections(fields.count());
    assert(through::links.open());
    for(unsigned i=0;i<sections.size();++i){
        assert(fields.inspect(i,sections[i],nullptr,0));
        assert(through::edition(i,sections[i].tt));
    }
    unsigned dated=0,renumbered=0;
    for(unsigned i=0;i<sections.size();++i){
        auto& tt=sections[i].tt;
        for(int run=0;*tt.label(run);++run)for(unsigned d=0;d<through::Days;++d){
            through::links.each(i*2048+run,d,[&](uint16_t dest,unsigned shift,const uint8_t* calls){
                auto from=tt.plan({run,through::Dates[d]});
                assert(from.n && unsigned(dest>>11)<sections.size());
                auto& table=sections[dest>>11].tt;
                auto to=table.plan({dest&2047,through::Dates[d+shift]});
                assert(to.n==1u+*calls && to.dep(0)>=from.publishedArr(from.n-1));
                for(unsigned j=1;j<to.n;++j){
                    auto c=calls+1+8*(j-1);
                    assert(val<uint32_t>(c)==((to.flags(j)&2)?0:to.stop(j).id));
                    assert(from.publishedArr(from.n-1)+val<uint32_t>(c+4)==to.publishedArr(j));
                }
                ++dated;renumbered+=strcmp(tt.label(run),table.label(dest&2047))!=0;
            });
        }
    }
    assert(dated>=through::EdgeBytes/through::Width && renumbered);
    printf("%u dated continuations including %u changes of train label.\n",dated,renumbered);
}
// Drive a synthetic constant-speed departure across the cut between
// route sections. Each new fix used to snap the marker back to metre zero.
static void clippedDeparture(FieldTrips& fields,const SwissGraph& rails){
    using namespace ridebook;
    int line=0;while(unsigned(line)<fields.count() && strcmp(fields.title(line),"Ticino"))++line;
    Timetable tt;assert(fields.open(line,tt,nullptr,0));
    int run=0;while(*tt.label(run) && strcmp(tt.label(run),"IC21 667"))++run;
    RunKey key{run,20261213};auto q=tt.plan(key);
    assert(q.n>=2 && q.direction()==1 && q.stop(0).chain==0);
    StationLead lead;RideSession ride;ride.started=true;ride.pin(key);
    RailFusion bank;TunnelAnchor a{};
    auto project=[&](float x,int dir,float v,field::State state){return lead.pose(fields,line,x,dir,v,state);};
    auto origin=project(0,1,0,field::Tracked);
    std::vector<uint8_t> clean(field::Plane),buf(field::Plane);
    float previous=-INFINITY;
    for(int sec=0;sec<=27;++sec){
        float x=-300+15*sec;
        auto raw=origin.p+origin.d*x+field::V{origin.d.y,-origin.d.x}*7;
        RideReading r{0,uint32_t(1000*(sec+1)),uint32_t(q.dep(0)+35+sec),line,54,4,raw,{},false,origin.d};
        auto on=fields.on(line,raw,r.course,15,0,400,q).loc;
        auto last=a;serviceAnchor(a,last,r,q,on);
        lead.observe(rails,fields,line,q,r,on,a);
        assert(a.at==r.tick && a.sigma<25 && fabsf(a.measured()-x)<8);
        for(unsigned offset:{0u,200u,800u}){
            auto now=r.tick+offset;
            auto e=bank.at(tt,ride,a,now);auto d=bank.current(tt,ride,a,now);
            MapEstimate m;assert(m.service(e,d,true,true,false,project));
            float centre=e.point.chain;
            assert(centre>previous && centre==d->median() && d->probability(centre-2,centre+2)>0);
            assert(field::norm(m.pose.p-raw)<25);previous=centre;
            Page page{int32_t(m.pose.p.x),int32_t(m.pose.p.y),1.6f,0,1,0,1,0,0};
            assert(drawRibbon(buf.data(),clean.data(),page,{},false,MapRows,*d,fields.length(line),
                              [&](float s){return project(s,1,0,field::Coasting);})>0);
            auto pt=page.pixel(m.pose.p);bool ink=false;
            for(int u=lroundf(pt.x)-2;u<=lroundf(pt.x)+2;++u)for(int v=lroundf(pt.y)-2;v<=lroundf(pt.y)+2;++v)
                ink|=(buf[(539-u)*field::Stride+v/8]&(128>>(v%8)))!=0;
            assert(ink);
        }
    }
}
int main(int argc,char** argv){
    delayChoices();
    assert(argc>=2);std::string app=std::string(argv[1])+"/";
    auto travel=bytes(app+"travel.bin"),pilot=bytes(app+"year.bin"),places=bytes(app+"places.bin");
    FieldTrips lines;ridebook::StationPlaces sites;ridebook::RideSession trip;
    assert(lines.begin(travel.data(),travel.size()) && sites.begin(places.data(),places.size()));
    boarding::Directory menu(lines,sites);uint16_t out[boarding::Count];
    auto n=menu.search("",false,out);assert(n==boarding::Count);
    for(auto k:out)assert(std::strcmp(menu.name(k),"?"));
    auto find=[&](const char* q,bool onward=false){auto hits=menu.search(q,onward,out);assert(hits);return out[0];};
    assert(!strcmp(menu.name(find("zurich hb")),"Z\xfc" "rich HB"));
    assert(!strcmp(menu.name(find("arthgold")),"Arth-Goldau"));
    assert(!strcmp(menu.name(find("arth gold")),"Arth-Goldau"));
    // First morning of the new Swiss timetable. Check the actual flash
    // decoder and the on-device station directory, including the short leg.
    {
        constexpr uint32_t t=1797153420; // 10:17 local, 13 December 2026
        unsigned centre=find("meggen zentrum"),arth=find("arth gold");
        for(int dt:{-120,0,45,90}){
            menu.scan(pilot.data(),pilot.size(),centre,arth,t+dt,
                      dt>0?boarding::Relation::Previous:boarding::Relation::Here);
            assert(menu.complete);
            bool seen=false;
            for(unsigned k=0;k<menu.n;++k)
                if(!strcmp(menu.rows[k].train,"S3 21337") && menu.rows[k].dep==t)seen=true;
            assert(seen);
        }
    }
    unsigned eng=find("engelberg"),luzern=find("luzern");
    constexpr uint32_t dep=1797080520;
    auto scan=[&](unsigned start,unsigned end,uint32_t now){menu.scan(pilot.data(),pilot.size(),start,end,now);assert(menu.complete);};
    {
        // The 12:02 RE80 crosses the Ticino/Milano map cut as one GTFS trip.
        using namespace ridebook;
        constexpr uint32_t dep=1797159720;
        auto lug=find("lugano"),mil=find("milano centrale"),como=find("como s giovanni");
        auto choose=[&](const char* name){
            auto row=std::find_if(menu.rows,menu.rows+menu.n,[&](auto& r){return !strcmp(r.train,name);});
            assert(row!=menu.rows+menu.n && row->onward.n);
            return *row;
        };
        scan(lug,boarding::Count,dep-90);
        assert(find("milano centrale",true)==mil && find("como s giovanni",true)==como);
        assert(choose("RE80 25519").to==mil && !menu.search("genova",true,out));
        scan(lug,como,dep-90);
        auto local=choose("RE80 25519");
        assert(local.to==como && local.arr==dep+33*60 && local.onward.end==1);
        menu.scan(pilot.data(),pilot.size(),find("mendrisio"),mil,dep+8*60,boarding::Relation::Next);
        assert(choose("RE80 25519").arr==dep+74*60);
        scan(lug,mil,dep-60);
        auto row=choose("RE80 25519");
        assert(row.dep==dep && row.arr==dep+74*60 && row.to==mil && row.onward.n==1);
        Timetable tt;assert(lines.open(row.line,tt,nullptr,0));
        auto plan=tt.plan(row.key);assert(plan.n==4 && row.end==3 && plan.arr(3)==dep+24*60);
        row.utcMs=1000ll*dep;row.at=1000;
        RideSession s;s.pin(row.key,row);RailFusion bank;
        auto at=[&](int seconds){return bank.at(tt,s,{},row.at+1000*seconds);};
        auto before=at(23*60);assert(!through::advance(lines,tt,s,&before));
        auto wait=at(25*60);assert(through::advance(lines,tt,s,&wait));
        assert(s.fromCall() && !s.hint.onward.n && !strcmp(tt.label(s.selected.run),"RE80 25519"));
        auto next=tt.plan(s.selected);
        assert(next.n==6 && next.arr(s.hint.end)==row.arr);
        assert(at(29*60-1).point.platform && !at(30*60).point.platform);
        auto over=at(32*60);assert(over.point.next==1 && over.point.ok && over.scheduleOnly);
        // A fresh fix across the cut also carries the selected intermediate destination.
        int line=lines.active();Position gps{dep+31*60,next.stop(0).chain+1600*next.direction(),next.direction()};
        assert(lines.open(local.line,tt,nullptr,0));
        local.utcMs=1000ll*dep;local.at=1000;s.pin(local.key,local);
        assert(!through::advance(lines,tt,s,nullptr,local.line,gps));
        assert(through::advance(lines,tt,s,nullptr,line,gps) && s.hint.end==1);
        assert(tt.plan(s.selected).stop(1).id==menu.point(como).id);
        // Two separate GTFS trips with a type 4 link at Mendrisio.
        scan(lug,como,dep);
        auto change=choose("S10 25769");assert(change.dep==dep+240 && change.arr==dep+48*60);
        assert(lines.open(change.line,tt,nullptr,0));
        change.utcMs=1000ll*dep;change.at=1000;s.pin(change.key,change);
        auto connection=at(26*60);
        assert(through::advance(lines,tt,s,&connection));
        assert(!strcmp(tt.label(s.selected.run),"S10 25169") && s.hint.onward.n==1);
        assert(at(29*60).point.platform && !at(32*60).point.platform);
        auto leg=tt.plan(s.selected);
        Position moving{dep+32*60,leg.stop(0).chain+1100*leg.direction(),leg.direction()};
        auto known=through::observed(change.line,change.key,lines.active(),tt,moving);
        assert(sameRun(known,s.selected));
        moving.dir*=-1;
        assert(through::observed(change.line,change.key,lines.active(),tt,moving).run<0);
        // The longer Italian publications cover both sides of the border.
        scan(lug,mil,dep-213*60);
        assert(choose("EC 11").arr==dep-131*60);
        scan(mil,lug,dep-295*60);
        assert(choose("EC 10").arr==dep-214*60);
        scan(lug,mil,dep-60);
        for(unsigned j=0;j<menu.n;++j){
            assert(strcmp(menu.rows[j].train,"S10 25769"));  // ends in Como
            assert(strcmp(menu.rows[j].train,"RE80 25821")); // ends at Chiasso
        }
    }
    boarding::Screen screen(lines,sites);screen.start=eng;WorldZones zones;
    // One batch can contain duplicate letters, corrections and spaces.
    {boarding::Screen input(lines,sites);input.open(View::Board);
        std::vector<uint8_t> batch;
        for(char key:std::string("arth gg<oldau")){
            auto pos=strchr(input.Letters,key);
            batch.push_back(pos?pos-input.Letters:27);
        }
        input.edit(View::Board,batch.data(),batch.size());
        assert(!strcmp(input.text,"arth goldau") && input.found && input.hits[0]==find("arthgold"));
    }
    auto z=bytes(app+"zones.bin");unsigned long size=val<uint32_t>(z.data()+4);std::vector<uint8_t> data(size);
    assert(uncompress(data.data(),&size,z.data()+8,z.size()-8)==Z_OK && zones.begin(data.data(),size));
    strcpy(screen.text,"121220261402");assert(screen.clockUTC(zones)==dep);
    for(auto invalid:{"12122026146","310220261402","121220262400","121220261460","290320260230"}){
        strcpy(screen.text,invalid);assert(!screen.clockUTC(zones));
    }
    scan(eng,boarding::Count,dep-180);
    assert(find("luzern",true)==luzern && !menu.search("zurich",true,out));
    assert(!menu.search("engelberg",true,out));
    scan(eng,luzern,dep-180);
    for(unsigned i=0;i<menu.n;++i)std::cout<<menu.rows[i].train<<" "<<menu.rows[i].departureClock<<"\n";
    assert(menu.n && !strcmp(menu.rows[0].train,"IRLEX 2975"));
    auto row=menu.rows[0];assert(row.dep==dep && row.arr==dep+47*60);
    ridebook::Timetable tt;assert(lines.open(row.line,tt,nullptr,0));auto plan=tt.plan(row.key);
    auto forecast=[&](int seconds){return projected(plan,row,(int64_t(dep)+seconds)*1000);};
    assert(forecast(-180).platform && forecast(-180).chain==plan.stop(0).chain);
    auto run=forecast(320);assert(run.ok && run.speed>0 && run.dir==-1 && forecast(310).chain>run.chain);
    // Wolfenschiessen to Niederrickenbach: 2306 m in 120 seconds
    // including the inferred dwell. A brisk run needs at least 94 s.
    assert(plan.publishedArr(3)==plan.dep(3) && plan.dep(3)-plan.arr(3)==26);
    assert(!forecast(1293).platform && forecast(1294).platform && forecast(1319).platform);
    assert(forecast(1570).platform && forecast(1570).speed==0 && forecast(1630).speed>0);
    assert(forecast(2820).platform && !forecast(7500).ok);
    assert(!trip.started && !trip.events.n && !trip.meter.visit_count);
    unsigned st=find("stans",true);std::cout<<"stans: "<<menu.name(st)<<"\n";
    scan(eng,st,dep);assert(menu.n && menu.rows[0].arr==dep+1890); // Stans: 14:33:30 arrival for 14:34 departure
    scan(eng,find("zurich hb"),dep);assert(!menu.n);
    scan(find("zurich hb"),find("chur"),dep);assert(menu.n);
    scan(find("genova piazza"),find("ventimiglia"),dep+86400);assert(menu.n);
    assert(!strcmp(menu.name(find("genova")),"Genova Piazza Principe"));
    menu.scan(pilot.data(),pilot.size(),eng,luzern,dep+35*60,boarding::Relation::Here,3);
    assert(menu.n && menu.rows[0].dep==dep && menu.rows[0].lag>=2100);
    for(unsigned i=0;i<menu.n;++i)assert(menu.rows[i].arr+3600>=dep+35*60);
    auto interlaken=find("interlaken ost");
    scan(luzern,interlaken,dep+64*60-120);
    assert(menu.n && !strcmp(menu.rows[0].train,"LIX 2930"));
    auto express=menu.rows[0];assert(express.dep==dep+64*60 && express.arr==dep+172*60);
    assert(lines.open(express.line,tt,nullptr,0));auto br=tt.plan(express.key);
    // Giswil: last fix at 15:35:22, 159 m from the station reference, no settled visit.
    // The projected offset below reproduces the observed -105 s prediction on the departing leg.
    auto g=br.stop(3);assert(g.id==8508312 && br.dep(3)-br.arr(3)==120);
    const auto utc=uint32_t(br.arr(3)+22),tick=UINT32_MAX-20000;
    ridebook::RideSession rider;rider.started=true;rider.selected=express.key;rider.lastUtc=utc;rider.lastAt=tick;
    ridebook::TunnelAnchor fix{{utc,g.chain+149,1,0},tick,0,0,1.8f,18};
    rider.position=rider.compared=fix.fix;
    ridebook::RailFusion bank;
    auto at=[&](uint32_t ms){return bank.at(tt,rider,fix,tick+ms).point;};
    auto first=bank.at(tt,rider,fix,tick+6100);char footer[66];
    badge::TripStrip{}.format(footer,rider,tt,tick+6100,&first.point);
    std::cout<<"Giswil at +6.1 s: marker "<<first.point.speed<<" m/s, wait weight "<<first.departure.waiting<<", "<<footer<<"\n";
    assert(first.departure.waiting>.99f && first.speedKnown && strstr(footer,"15:43  ~on time"));
    for(unsigned t:{0u,6100u,40000u,97000u,97999u}){
        auto current=bank.at(tt,rider,fix,tick+t);auto f=current.point;
        assert(current.departure.waiting==first.departure.waiting && current.speedKnown);
        assert(f.ok && f.platform && f.atStation==g.id && f.chain==fix.fix.chain && !f.speed && f.delay==0);
        assert(f.next==4 && !bank.ahead(tt,rider,fix,tick+t,97999-t).speed);
    }
    assert(!at(98000).speed && at(108000).speed>0 && at(108000).chain>fix.fix.chain);
    assert(at(458000).platform && at(458000).atStation==br.stop(4).id);
    assert(!rider.events.n && !rider.meter.visit_count && !rider.meter.visit_ms);
    // The same in-flight position can come from either end of the current leg.
    auto contextual=[&](unsigned site,unsigned dest,uint32_t now,boarding::Relation relation,unsigned delay=0){
        menu.scan(pilot.data(),pilot.size(),site,dest,now,relation,delay);
        for(unsigned j=0;j<menu.n;++j)if(!strcmp(menu.rows[j].train,"LIX 2930"))return menu.rows[j];
        return boarding::Departure{};
    };
    unsigned giswil=find("giswil"),kaiser=find("kaiserstuhl ow");
    assert(!strcmp(menu.name(giswil),"Giswil")); // exact name before Hergiswil NW
    auto mid=uint32_t(br.dep(3)+180);
    auto prev=contextual(giswil,interlaken,mid,boarding::Relation::Previous);
    auto next=contextual(kaiser,interlaken,mid,boarding::Relation::Next);
    assert(prev.board==3 && next.board==3 && prev.observed==mid && !next.lag);
    for(auto x:{prev,next}){
        auto p=projected(br,x,int64_t(mid)*1000);
        assert(p.ok && p.next==4 && !p.platform && p.chain>g.chain && p.chain<br.stop(4).chain);
    }
    assert(!contextual(luzern,interlaken,express.dep-5,boarding::Relation::Next).observed);
    assert(!contextual(interlaken,boarding::Count,express.arr-30,boarding::Relation::Previous).observed);
    auto terminal=contextual(interlaken,interlaken,express.arr-60,boarding::Relation::Next);
    assert(terminal.observed && terminal.end==br.n-1 && terminal.arr==terminal.dep);
    assert(!contextual(kaiser,kaiser,mid+600,boarding::Relation::Next).observed);
    auto late=contextual(kaiser,kaiser,mid+600,boarding::Relation::Next,1);
    assert(late.observed==mid+600 && late.lag>420);
    auto actual=projected(br,late,int64_t(late.observed)*1000);
    assert(actual.ok && actual.next==4 && actual.chain<br.stop(4).chain && actual.delay==late.lag);
    assert(projected(br,late,(br.arr(4)+late.lag+15)*1000).platform);
    auto here=contextual(giswil,interlaken,mid,boarding::Relation::Here,1);
    assert(here.lag>=180 && projected(br,here,int64_t(mid)*1000).atStation==g.id);
    // The following stop can be the destination. Check both sides of the
    // Brienz call, including an observation made before the picker closes.
    auto brienz=find("brienz");assert(!strcmp(menu.name(brienz),"Brienz"));
    unsigned b=br.n-2;assert(!strcmp(tt.name(br.stop(b).id),"Brienz"));
    for(auto role:{boarding::Relation::Next,boarding::Relation::Here,boarding::Relation::Previous}){
        auto when=uint32_t(role==boarding::Relation::Next?br.arr(b)-90:
            role==boarding::Relation::Here?br.dep(b)-10:br.dep(b)+180);
        auto pick=contextual(brienz,interlaken,when,role);
        assert(pick.observed==when && pick.call==b && pick.end==br.n-1);
        auto pos=projected(br,pick,int64_t(when)*1000);
        assert(pos.ok && pos.platform==(role==boarding::Relation::Here));
        assert(pos.next==int(role==boarding::Relation::Next?b:b+1));
        auto after=projected(br,pick,br.dep(b)*1000+30000);
        assert(after.ok && after.chain>br.stop(b).chain);
    }
    // The map, evidence profile and lookahead all use the same path before a first fix.
    ridebook::RideSession cold;cold.selected=express.key;cold.hint=express;
    cold.hint.utcMs=br.dep(b)*1000;cold.hint.at=tick;
    auto before=bank.at(tt,cold,{},tick-5000);
    auto ahead=bank.ahead(tt,cold,{},tick-5000,35000);
    auto started=bank.at(tt,cold,{},tick+30000);
    ridebook::PositionDensity profile;bank.describe(tt,cold,{},tick+30000,profile);
    assert(before.point.platform && !ahead.platform && ahead.chain==started.point.chain);
    assert(profile.n==1 && profile.paths[0].chain==ahead.chain && profile.paths[0].sigma==started.positionSpread);
    assert(!cold.started && !cold.position.utc && !cold.trail.n && !cold.events.n && !cold.meter.visit_count);
    // The first bore after Brienz lasts about 56 s. Delay the simulated fade
    // by a minute. A station hint supplies the time but no fictitious GPS fix.
    auto rfData=bytes(app+"portals.bin"),swiss=bytes(app+"swiss.bin");
    ridebook::RailPortals portals;
    assert(portals.open(rfData.data(),rfData.size(),ridebook::record_crc(travel.data(),travel.size()),
                        ridebook::record_crc(swiss.data(),swiss.size()),lines.count()));
    ridebook::RailRadio rf;
    for(int t=45;t<=155;t+=5){
        bool low=t>=85 && t<140;
        auto now=tick+1000*t;
        if(rf.sample(now,express.line,3,12,low?0:4,low?0:2,0))
            bank.condition(tt,cold,{},now,rf,portals);
        if(t==105)assert(rf.latest().contrast>0 && bank.at(tt,cold,{},now).reports==13);
    }
    auto lateBore=bank.at(tt,cold,{},tick+155000);
    assert(lateBore.reports==23 && lateBore.shift>30 && lateBore.shift<75);
    assert(lateBore.point.delay==lroundf(lateBore.shift) && !cold.started && !cold.events.n);
    assert(!bank.at(tt,cold,{},tick+155000).point.platform);
    cold.started=true;
    ridebook::TunnelAnchor fresh{{uint32_t(br.dep(b)+31),br.stop(b).chain+10,1},tick+31000,0,0,4,6};
    auto fixed=bank.at(tt,cold,fresh,fresh.at);
    // The leg starts only 10 m behind this fix: the lower tail ends at the platform.
    assert(fixed.point.chain==fresh.fix.chain && fixed.positionSpread>5 && fixed.positionSpread<=fresh.sigma);
    // Isolate the original delay interval from subsequent motion.
    // Use real calls and compare the edges with the two boundary clocks.
    for(unsigned j=0;j<ridebook::DelayBand::Count;++j){
        auto d=ridebook::DelayBand::choose(j);
        auto h=contextual(luzern,interlaken,express.dep+d.lo,boarding::Relation::Here,j);
        assert(h.observed && h.lag==d.centre && h.delay.lo==d.lo && h.delay.hi==d.hi);
        ridebook::RideSession manual;manual.selected=h.key;manual.hint=h;
        auto when=(int64_t(express.dep)+d.centre+90)*1000;
        manual.hint.utcMs=when;manual.hint.at=tick;
        ridebook::MotionNoise fixedPace;fixedPace.fraction=0;
        ridebook::RailFusion model(fixedPace);auto est=model.at(tt,manual,{},tick);
        ridebook::PositionDensity law;model.describe(tt,manual,{},tick,law);
        assert(est.point.ok && est.scheduleOnly && est.point.delay==d.centre);
        assert(law.n==1 && est.point.chain==law.median() && est.clockSpread>0);
        h.lag=d.hi-1;auto last=projected(br,h,when);h.lag=d.lo;auto first=projected(br,h,when);
        assert(last.ok && first.ok && fabsf(last.chain-law.paths[0].low)<1 && fabsf(first.chain-law.paths[0].high)<1);
        ridebook::RailFusion running;
        auto current=running.query(tt,manual,{},tick);
        assert(current.valid() && current.estimate.point.delay==d.centre);
        assert(current.density->paths[0].low<=law.paths[0].low+.1f && current.density->paths[0].high>=law.paths[0].high-.1f);
        assert(!manual.started && !manual.meter.visit_count && !manual.events.n);
    }
    // A late train still at the boarding platform. Presence rules out
    // earlier departures and keeps the remaining tail of the rider's band.
    {
        using namespace ridebook;
        auto h=contextual(luzern,interlaken,express.dep+360,Relation::Here,4);
        assert(h.lag==3600 && h.delay.before(3600)==.5f);
        h.utcMs=int64_t(h.observed)*1000;h.at=tick;
        RideSession s;s.pin(h.key,h);s.started=true;
        RailFusion model;
        auto stop=br.stop(h.board);int dir=br.direction();
        for(int seconds:{480,3000,3600,3900}){
            auto at=tick+uint32_t(1000*(seconds-360));
            TunnelAnchor fix{{uint32_t(express.dep+seconds),stop.chain+dir*95,dir},at,0,0,0,8};
            int median=DelayBand::choose(4,seconds).quantile(.5f);
            for(unsigned gap:{0u,120000u}){
                auto e=model.at(tt,s,fix,at+gap);PositionDensity d;
                model.describe(tt,s,fix,at+gap,d);
                assert(e.point.platform && e.point.atStation==stop.id && !e.point.speed && !e.scheduleOnly);
                assert(d.median()==fix.measured() && e.measuredLag==median && e.point.delay==median);
                if(seconds==480)assert(d.paths[0].low==d.paths[0].high);
            }
            auto leave=at+uint32_t(1000*(median-seconds));
            assert(model.at(tt,s,fix,leave-1).point.platform);
            assert(model.at(tt,s,fix,leave+30000).point.speed>0);
        }
        // A genuine early release relative to the rider's estimate.
        TunnelAnchor moving{{uint32_t(express.dep+510),stop.chain+dir*130,dir},tick+150000,0,0,8,7};
        assert(model.at(tt,s,moving,moving.at+30000).point.speed>0);
        assert(!s.events.n && !s.meter.visit_count);
    }
    auto turning=projected(br,express,(int64_t(express.dep)+73*60)*1000);
    assert(turning.platform && turning.atStation==8508308 && turning.speed==0);
    assert(projected(br,express,(int64_t(express.dep)+77*60)*1000).speed>0);
    cold.changeLine();assert(!cold.fromCall());
    // A cross-border train must keep its own identity through the turn at Bern.
    // Test the directed no-fix picker after both the origin and a later call.
    constexpr uint32_t ice=1797091140;
    auto olten=find("olten");
    for(auto site:{interlaken,find("spiez"),find("thun")}){
        unsigned age=site==interlaken?180:site==find("spiez")?1500:2400;
        menu.scan(pilot.data(),pilot.size(),site,olten,ice+age,boarding::Relation::Previous);
        auto select=std::find_if(menu.rows,menu.rows+menu.n,[](const auto& x){return !strcmp(x.train,"ICE 100");});
        assert(select!=menu.rows+menu.n && select->arr==ice+91*60);
        ridebook::Timetable service;assert(lines.open(select->line,service,nullptr,0));
        auto plan=service.plan(select->key);assert(plan.n==6 && plan.dep(0)==ice);
        assert(plan.stop(4).id==8507000 && plan.dep(4)-plan.arr(4)==480);
        if(site==interlaken){
            // The real ICE 100 stop at Spiez has equal GTFS times. Project
            // both an on-time approach and the recorded +131 s scenario.
            float west=plan.stop(1).chain,spiez=plan.stop(2).chain;
            float mean=(spiez-west)/(plan.arr(2)-plan.dep(1));
            for(unsigned k:{2u,3u}){
                assert(plan.publishedArr(k)==plan.dep(k) && plan.arr(k)+30==plan.dep(k));
                auto dwell=projected(plan,*select,(plan.dep(k)-20)*1000);
                assert(dwell.platform && dwell.atStation==plan.stop(k).id && dwell.delay==0);
                assert(!projected(plan,*select,(plan.dep(k)+20)*1000).platform);
            }
            assert(plan.dep(2)==ice+24*60 && plan.dep(3)==ice+35*60);
            for(int lag:{0,131}){
                uint32_t first=uint32_t(plan.dep(1)+480);
                ridebook::TunnelAnchor entry{{first,west+(480-lag)*mean,1},tick,0,0,mean,15};
                ridebook::RideSession train;train.started=true;train.selected=select->key;
                ridebook::RailFusion model;
                for(int seconds:{-70,-40,-30,-10,-1,0,10,60,130,165,240}){
                    uint32_t at=tick+uint32_t((plan.dep(2)-first+seconds)*1000);
                    auto e=model.at(service,train,entry,at);
                    ridebook::PositionDensity p;model.describe(service,train,entry,at,p);
                    assert(e.point.ok && p.n==1 && p.median()==e.point.chain);
                    assert(p.below(e.point.chain)<=.5001f && p.below(e.point.chain,true)>=.4999f);
                    float incoming=p.below(spiez),departed=1-p.below(spiez,true);
                    if(seconds<=0)assert(departed==0 && p.paths[0].high<=spiez);
                    if(!lag && seconds==-40)assert(incoming>.5f && incoming<.9f);
                    if(!seconds && !lag)assert(e.point.chain==spiez);
                    if(seconds==240)assert(departed>.5f && e.point.chain>spiez);
                    if(seconds==-70 || seconds==0 || seconds==165)
                        std::printf("Spiez lag %d t%+d: approach %.4f, platform %.4f, departed %.4f, median %+.1f m\n",
                            lag,seconds,incoming,1-incoming-departed,departed,e.point.chain-spiez);
                }
            }
            // A verified railway and a NEW receiver point, 188 m to one side.
            // The marker is deliberately 30 m behind. It must not be used as GPS.
            auto course=lines.pose(select->line,plan.stop(1).chain+3000,1,16,field::Coasting);
            course.edge=1;
            auto raw=course.p+course.d*30+field::V{-course.d.y,course.d.x}*188;
            auto measured=lines.supported(select->line,raw,course.d,16,course);
            assert(measured.line==select->line && measured.loc.dir==1 && measured.loc.lateral2>100*100);
            assert(lines.supported(select->line,raw,course.d,2,course).line<0);
            assert(lines.supported(select->line,raw,course.d*(-1),16,course).line<0);
            ridebook::RideSession wide;ridebook::TunnelAnchor anchor;
            RideReading obs{0,5000,ice+510,select->line,57.6f,7,raw,measured.loc,false};
            obs.coarse=hypotf(7,sqrtf(measured.loc.lateral2));
            obs.record(service,wide,select->line,&sites);anchorRide(anchor,obs,service,wide,select->line,&sites);
            assert(wide.choices(service,5000,{},select->key).includes);
            assert(anchor.fix.chain==measured.loc.s && anchor.sigma==obs.coarse);
            assert(!wide.trail.n && !wide.events.n && !wide.trail.passed && !wide.meter.visit_count);
        }
        auto wait=projected(plan,*select,(plan.dep(4)-1)*1000);
        assert(wait.platform && wait.atStation==8507000 && wait.next==5);
    }
    // Bern: the incoming and outgoing legs share track. A lateral GPS error
    // can put the network marker on a nearby terminus. Condition on ICE 100.
    constexpr uint32_t arrival=1797094560,departure=1797095040;
    // From / To after a train change: the same departure can have an hour
    // of delay when the rider arrives for the next hourly service.
    constexpr uint32_t ir=1797097800;
    for(unsigned j:{0u,4u}){
        menu.scan(pilot.data(),pilot.size(),olten,luzern,ir+3600*(j==4)-60,boarding::Relation::Here,j);
        assert(menu.n && !strcmp(menu.rows[0].train,"IR27 2483") && menu.rows[0].dep==ir && menu.rows[0].arr==ir+2400);
        if(!j)ir27Gap(lines,menu.rows[0]);
    }
    scan(find("bern"),olten,arrival-120);
    auto pick=std::find_if(menu.rows,menu.rows+menu.n,[](const auto& x){return !strcmp(x.train,"ICE 100");});
    assert(pick!=menu.rows+menu.n && pick->board==4 && pick->dep==departure);
    auto train=pick->key;int line=pick->line;ridebook::Timetable service;
    assert(lines.open(line,service,nullptr,0));auto q=service.plan(train);
    const float stop=q.stop(4).chain;
    auto project=[&](float s,int d,float v,field::State k){return lines.pose(line,s,d,v,k);};
    auto enter=project(stop-220,1,7,field::Tracked);
    auto leave=enter;leave.d=leave.d*(-1);
    ridebook::RideSession bern;bern.started=true;bern.selected=train;
    ridebook::RailFusion filter;
    for(bool outbound:{false,true}){
        auto path=outbound?leave:enter;
        auto raw=path.p+field::V{path.d.y,-path.d.x}*85;
        auto hit=lines.on(line,raw,path.d,7,0,400,q);
        assert(hit.line==line && hit.loc.dir==1 && (hit.loc.s>stop)==outbound);
        RideReading obs{0,tick,outbound?departure+45:arrival-60,line,25.2f,6,raw,{},false};
        ridebook::TunnelAnchor a{};
        serviceAnchor(a,{},obs,q,hit.loc);
        assert(a.fix.utc==obs.utc && a.sigma>50 && a.fix.chain==hit.loc.s);
        auto now=tick+(outbound?0:180000);
        auto result=filter.at(service,bern,a,now);
        MapEstimate map;map.pose.p=raw;
        assert(map.service(result,filter.current(service,bern,a,now),bern.bound(),outbound,!outbound,project) && map.visible());
        ridebook::PositionDensity p;filter.describe(service,bern,a,now,p);
        assert(p.n && p.median()==map.loc.s && map.loc.s==result.point.chain);
        assert(outbound?map.loc.s>stop:map.loc.s==stop);
        assert(field::norm(map.pose.p-raw)>45);
        assert(!bern.meter.visit_count && !bern.events.n);
    }
    // A clipped departure-only section can retain an opposite-direction fix
    // received during station search. Use the actual rider observation through
    // the wait and departure, until a compatible measurement arrives.
    for(unsigned i=0;i<lines.count();++i)if(!strcmp(lines.title(i),"Mittelland fast")){
        assert(lines.open(i,service,nullptr,0));int run=0;
        while(*service.label(run) && strcmp(service.label(run),"ICE 100"))++run;
        ridebook::RunKey key{run,20261212};auto clipped=service.plan(key);
        assert(clipped.n==2 && clipped.dep(0)==departure);
        bern.changeLine();bern.selected=key;bern.hint.key=key;bern.hint.line=i;bern.hint.end=1;
        bern.hint.utcMs=int64_t(arrival-120)*1000;bern.hint.at=tick;bern.hint.observed=arrival-120;
        ridebook::TunnelAnchor opposite{{arrival-60,clipped.stop(0).chain-240,1},tick+60000,0,0,7,9};
        assert(!ridebook::onRun(clipped,opposite));
        for(unsigned seconds:{180u,599u,730u}){
            auto now=tick+seconds*1000;auto position=filter.at(service,bern,opposite,now);
            ridebook::PositionDensity d;filter.describe(service,bern,ridebook::measuredAnchor(service,bern,opposite,now),now,d);
            assert(position.scheduleOnly && d.n && d.median()==position.point.chain);
            assert(seconds<600?position.point.platform:position.point.chain<clipped.stop(0).chain);
        }
        auto back=opposite;back.fix.dir=-1;back.fix.utc=departure+60;back.at=tick+660000;
        auto good=filter.at(service,bern,back,back.at);
        assert(good.point.ok && !good.scheduleOnly && good.point.chain==back.fix.chain);
    }
    SwissGraph rails;assert(rails.begin(swiss.data(),swiss.size()));
    clippedDeparture(lines,rails);
    allContinuations(lines);
    std::cout<<n<<" mapped places. Dated boarding, directed stops, walking gap and schedule-only movement passed.\n";
}
