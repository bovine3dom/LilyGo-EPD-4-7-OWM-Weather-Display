// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/boarding_screen.h"
#include <zlib.h>
#include "../tools/ridebook/rail_fusion.hpp"
#include "../firmware/atlas_pro/src/trip_strip.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
using namespace badge;
static std::vector<uint8_t> bytes(const std::string& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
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
    unsigned eng=find("engelberg"),luzern=find("luzern");
    constexpr uint32_t dep=1797080520;
    auto scan=[&](unsigned start,unsigned end,uint32_t now){menu.scan(pilot.data(),pilot.size(),start,end,now);assert(menu.complete);};
    boarding::Screen screen(lines,sites);screen.start=eng;WorldZones zones;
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
    for(unsigned i=0;i<menu.n;++i)std::cout<<menu.rows[i].train<<" "<<menu.rows[i].at<<"\n";
    assert(menu.n && !strcmp(menu.rows[0].train,"IRLEX 2975"));
    auto row=menu.rows[0];assert(row.dep==dep && row.arr==dep+47*60);
    ridebook::Timetable tt;assert(lines.open(row.line,tt,nullptr,0));auto plan=tt.plan(row.key);
    auto forecast=[&](int seconds){return boarding::projected(plan,row,(int64_t(dep)+seconds)*1000);};
    assert(forecast(-180).platform && forecast(-180).chain==plan.stop(0).chain);
    auto run=forecast(320);assert(run.ok && run.speed>0 && run.dir==-1 && forecast(310).chain>run.chain);
    assert(forecast(1570).platform && forecast(1570).speed==0 && forecast(1630).speed>0);
    assert(forecast(2820).platform && !forecast(7500).ok);
    assert(!trip.started && !trip.events.n && !trip.meter.visit_count);
    unsigned st=find("stans",true);std::cout<<"stans: "<<menu.name(st)<<"\n";
    scan(eng,st,dep+600);assert(menu.n && menu.rows[0].arr==dep+1920);
    scan(eng,find("zurich hb"),dep);assert(!menu.n);
    scan(find("zurich hb"),find("chur"),dep);assert(menu.n);
    scan(find("genova piazza"),find("ventimiglia"),dep+86400);assert(menu.n);
    assert(!strcmp(menu.name(find("genova")),"Genova Piazza Principe"));
    scan(eng,luzern,dep+35*60);assert(menu.n && menu.rows[0].dep==dep);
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
    auto contextual=[&](unsigned site,unsigned dest,uint32_t now,boarding::Relation relation){
        menu.scan(pilot.data(),pilot.size(),site,dest,now,relation);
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
        auto p=boarding::projected(br,x,int64_t(mid)*1000);
        assert(p.ok && p.next==4 && !p.platform && p.chain>g.chain && p.chain<br.stop(4).chain);
    }
    assert(!contextual(luzern,interlaken,express.dep-5,boarding::Relation::Next).observed);
    assert(!contextual(interlaken,boarding::Count,express.arr-30,boarding::Relation::Previous).observed);
    auto terminal=contextual(interlaken,interlaken,express.arr-60,boarding::Relation::Next);
    assert(terminal.observed && terminal.end==br.n-1 && terminal.arr==terminal.dep);
    auto late=contextual(kaiser,kaiser,mid+600,boarding::Relation::Next);
    assert(late.observed==mid+600 && late.lag>420);
    auto actual=boarding::projected(br,late,int64_t(late.observed)*1000);
    assert(actual.ok && actual.next==4 && actual.chain<br.stop(4).chain && actual.delay==late.lag);
    assert(boarding::projected(br,late,(int64_t(late.observed)+75)*1000).platform);
    auto here=contextual(giswil,interlaken,mid,boarding::Relation::Here);
    assert(here.lag>=180 && boarding::projected(br,here,int64_t(mid)*1000).atStation==g.id);
    // The following stop can be the destination. Check both sides of the
    // Brienz call, including an observation made before the picker closes.
    auto brienz=find("brienz");assert(!strcmp(menu.name(brienz),"Brienz"));
    unsigned b=br.n-2;assert(!strcmp(tt.name(br.stop(b).id),"Brienz"));
    for(auto role:{boarding::Relation::Next,boarding::Relation::Here,boarding::Relation::Previous}){
        auto when=uint32_t(role==boarding::Relation::Next?br.arr(b)-90:
            role==boarding::Relation::Here?br.dep(b)-10:br.dep(b)+180);
        auto pick=contextual(brienz,interlaken,when,role);
        assert(pick.observed==when && pick.call==b && pick.end==br.n-1);
        auto pos=boarding::projected(br,pick,int64_t(when)*1000);
        assert(pos.ok && pos.platform==(role==boarding::Relation::Here));
        assert(pos.next==int(role==boarding::Relation::Next?b:b+1));
        auto after=boarding::projected(br,pick,br.dep(b)*1000+30000);
        assert(after.ok && after.chain>br.stop(b).chain);
    }
    auto turning=boarding::projected(br,express,(int64_t(express.dep)+73*60)*1000);
    assert(turning.platform && turning.atStation==8508308 && turning.speed==0);
    assert(boarding::projected(br,express,(int64_t(express.dep)+77*60)*1000).speed>0);
    std::cout<<n<<" mapped places. Dated boarding, directed stops, walking gap and schedule-only movement passed.\n";
}
