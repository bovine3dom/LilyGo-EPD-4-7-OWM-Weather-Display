// SPDX-License-Identifier: GPL-3.0-only
// Replay receiver sentences through the field recorder, the flash indexes and the Trip details renderer.
#include "../firmware/atlas_pro/src/ride_fix.h"
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../firmware/atlas_pro/src/trip_screens.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

using namespace badge;
using namespace ridebook;
using Bytes=std::vector<uint8_t>;
static Bytes readFile(const char* path){std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
static FieldTrips fields;
static const char* named(uint32_t id){return fields.station(id);}
struct Words {
    std::vector<std::string> lines;
    void clear(){lines.clear();}
    void text(int x,int y,int h,const char* s,int right=508){
        assert(x>=0 && x+int(std::strlen(s))*h/2<=right && right<=540 && y>=0 && y+h<=952);
        lines.emplace_back(s);
    }
    void box(int,int,int,int){}
    bool has(const char* s){return std::find(lines.begin(),lines.end(),s)!=lines.end();}
};

struct Rig {
    Book& map;StationPlaces& places;Timetable tt;RideSession trip;TunnelAnchor saved;Nmea nmea;FixBatch batch;EpochTicks ticks;RideEpochs epochs;
    explicit Rig(Book& b,StationPlaces& places):map(b),places(places){tt.otherName=named;}
    void line(const char* title){
        for(unsigned i=0;i<fields.count();++i)if(std::string(fields.title(i))==title){
            assert(fields.open(i,tt,nullptr,0));tt.otherName=named;trip.changeLine();return;}
        assert(false);
    }
    void poll(uint32_t now){
        NavFix f;if(nmea.pull(now,f))batch.push(f);
        auto commit=[&](RideReading r){r.record(tt,trip,fields.active(),&places);anchorRide(saved,r,tt,trip,fields.active(),&places);};
        batch.deliver(now,ticks,[&](const NavFix& nav,uint32_t tick){
            auto p=map.project(nav.lon,nav.lat);
            auto at=fields.on(fields.active(),p,{},nav.speed,0,260);
            epochs.push(rideReading(nav,tick,p,at.loc,fields.active()),commit);
        });
        epochs.drain(now,commit);trip.idle(epochs.observedThrough(now));
    }
    void sentence(const char* body,uint32_t now){
        unsigned check=0;for(auto p=body;*p;++p)check^=uint8_t(*p);
        char tail[8];std::snprintf(tail,sizeof(tail),"*%02X\r\n",check);NavFix f;
        for(char c:"$"+std::string(body)+tail)if(nmea.feed(c,now,f))batch.push(f);
        poll(now);
    }
    // Inputs in the atlas metre grid. GGA and RMC arrive in different UART drains.
    void epoch(unsigned second,float x,float y,const char* knots,const char* hdop="1.5"){
        double lon=9.+x/(111320*std::cos(47.1*3.141592653589793/180.)),lat=47.1+y/111132.;
        auto dm=[](double deg){return int(deg)*100+60*(deg-int(deg));};
        char when[16],body[150];unsigned now=1000+second*1000;
        std::snprintf(when,sizeof(when),"12%02u%02u.00",second/60,second%60);
        std::snprintf(body,sizeof(body),"GNGGA,%s,%010.5f,N,%011.5f,E,1,09,%s,400.0,M,0,M,,",when,dm(lat),dm(lon),hdop);
        sentence(body,now);poll(now+340);
        if(knots){
            std::snprintf(body,sizeof(body),"GNRMC,%s,A,%010.5f,N,%011.5f,E,%s,,101226,,,A",when,dm(lat),dm(lon),knots);
            sentence(body,now+600);
        }
    }
    Words details(uint32_t now){Words w;drawTrip(w,trip,tt,now,Notice::None);return w;}
};

// Compare cold acquisitions at published station centres with each actual field section active.
static void audit(const StationPlaces& places){
    std::vector<uint32_t> recovered;unsigned eligible=0,ambiguous=0;
    for(unsigned i=0;i<fields.count();++i){
        Timetable tt;assert(fields.open(i,tt,nullptr,0));
        for(unsigned j=0;j<tt.stations;++j){auto a=tt.anchors[j];assert(fields.station(a.id));
            auto fix=fields.on(i,{a.east,a.north},{},0,0,260);
            auto hit=places.locate(a.east,a.north,7);
            assert(!hit.id || fields.station(hit.id));
            if(hit.ambiguous){++ambiguous;continue;}
            if(hit.id!=places.canonical(a.id))continue;
            ++eligible;StationGate old;
            if(old.locate(tt.anchors,tt.stations,fix.loc.s<0?NAN:fix.loc.s,a.east,a.north,7)!=a.id &&
                    std::find(recovered.begin(),recovered.end(),a.id)==recovered.end())recovered.push_back(a.id);
        }
    }
    assert(eligible>100);
    std::cout<<eligible<<" attributable station/section centres, "<<ambiguous<<" ambiguous; "
             <<recovered.size()<<" unique stops recovered from misses on their own section:";
    for(auto id:recovered)std::cout<<" "<<fields.station(id);
    std::cout<<"\n";
}
static void olten(Book& book,StationPlaces& places){
    Rig r(book,places);r.line("Ponente"); constexpr int X=-82772,Y=27998; // Olten, on another railway
    for(int t=0;t<=45;++t){
        if(t==24)r.line("Rigi");    // the recorder's physical visit must survive the change
        auto k=t<5 || t>=42?"19.4":t==5?"0.2":t%7==0?nullptr:t%5==0?"":t%4==0?"1.9":"0.2";
        int dx=t<5?(t-5)*10:t<42?t%5-2:(t-41)*10;
        r.epoch(t,X+dx,Y+t%3,k);
        if(t==18){Visit open;assert(r.trip.meter.current_stop(open) && open.station==8500218);}
    }
    auto& m=r.trip.meter;assert(m.visit_count==1 && !m.excess_visits);
    auto v=m.visits[0];assert(v.station==8500218 && v.arrival_seen && v.departure_seen && v.observed_ms()==37000);
    assert(r.trip.speedFixes+r.trip.positionFixes==46 && r.trip.positionFixes && r.trip.speedFixes);
    assert(!r.trip.events.n && !r.trip.service.candidates && r.trip.selected.run<0);
    auto page=r.details(47000);assert(page.has("Olten") && page.has("37 s") && !page.has("Waiting for a station stop."));
    assert(r.trip.split(48000,[&](const RideMeter& saved){
        uint8_t bytes[MaxRecord];auto n=encode_record(bytes,sizeof(bytes),saved,{1,0,0,UINT32_MAX,0,""});
        return valid_record(bytes,n) && bytes[6]==1 && u32(bytes+60)==8500218 && u32(bytes+68)==37;
    }));
    assert(!r.trip.meter.visit_count);
}

static void genova(Book& book,StationPlaces& places){
    // Published stop position, matching field section loaded, no manual choice. The old gate still misses it.
    Rig r(book,places);r.line("Giovi");Anchor a{};
    for(unsigned i=0;i<r.tt.stations;++i)if(std::string(r.tt.name(r.tt.anchors[i].id))=="Genova Bolzaneto")a=r.tt.anchors[i];
    assert(a.id);
    auto at=fields.on(fields.active(),{a.east,a.north},{},0,0,260);StationGate old;
    assert(!old.locate(r.tt.anchors,r.tt.stations,at.loc.s<0?NAN:at.loc.s,a.east,a.north,7));
    for(unsigned t=0;t<40;++t)r.epoch(t,a.east+8*std::max(0,int(t)-34),a.north,t<4 || t>=34?"15":"0.2");
    assert(r.trip.meter.visit_count==1 && r.trip.meter.visits[0].observed_ms()==30000);
    auto w=r.details(41000);assert(w.has("Genova Bolzaneto") && w.has("30 s"));
    assert(r.trip.events.n==2 && r.trip.events.items[1].departure);
    // Between two Doppler readings, positions can witness a dated call. They establish presence
    // at this station, never a direction of travel or a fabricated running speed.
    Rig p(book,places);p.line("Giovi");
    for(unsigned t=0;t<=32;++t){
        p.epoch(t,a.east+int(t%3)+8*std::max(0,int(t)-29),a.north,t<4 || t==29 || t>=31?"16":nullptr);
        if(t==22){Visit v;assert(p.trip.meter.current_stop(v) && p.trip.position.utc &&
                        p.trip.position.stationOnly==a.id && p.trip.position.dir==0);
            assert(p.saved.station==a.id && p.saved.mps==0 && p.saved.fix.utc==p.trip.position.utc && p.saved.observed>=16);}
    }
    assert(p.trip.events.n==2 && p.trip.meter.visit_count==1 && p.trip.meter.visits[0].observed_ms()==25000);
    assert(p.trip.meter.visits[0].arrival_seen && p.trip.meter.visits[0].departure_seen);
}

static void positions(Book& book,StationPlaces& places){
    constexpr int X=-100019,Y=-45965; // Spiez: outside the installed timetable sections
    Rig r(book,places);r.line("Ponente");
    for(unsigned t=0;t<=25;t+=5){r.epoch(t,X+int(t%3),Y,nullptr);r.poll(1000+t*1000+1600);}
    auto& m=r.trip.meter;Visit open;
    assert(m.current_stop(open) && open.station==8507483 && open.observed_ms()==25000 && !open.arrival_seen);
    assert(r.trip.positionFixes==6 && !r.trip.speedFixes && !r.trip.lastUtc && !m.moving_ms && m.moving_quantile(50)==-1);
    auto page=r.details(28000);assert(page.has("Spiez") && page.has("25 s+"));
    r.poll(150000);assert(m.visit_count==1 && !m.current_stop(open) && m.visit_ms==25000 && m.missing_ms()>120000);
    assert(!m.visits[0].departure_seen && r.details(150000).has("Spiez"));
    r.epoch(155,X,Y,nullptr);r.poll(160000);assert(m.visit_count==1 && !m.current_stop(open));
    // Compare with the original field gate and the same genuine position stream.
    StationGate original;assert(!original.locate(r.tt.anchors,r.tt.stations,NAN,X,Y,6));
}

static void guards(Book& book,StationPlaces& places){
    constexpr int X=-34142,Y=-5663; // Arth-Goldau. The Rigi station is 128 m away.
    assert(places.locate(X,Y,7).id==8505004 && places.locate(X-127,Y-18,7).id==8505063);
    auto midpoint=places.locate(X-64,Y-9,7);assert(!midpoint.id && midpoint.ambiguous);
    assert(!places.locate(NAN,Y,7).id && !places.locate(X,Y,90).id);
    // The old gate drops both IDs when both station footprints contain the fix.
    Anchor both[]={{8505004,300,X,Y},{8505063,185,X-127,Y-18}};StationGate old;
    assert(!old.locate(both,2,300,X,Y,7));
    for(unsigned mode=0;mode<9;++mode){
        Rig r(book,places);r.line("Rigi");
        for(unsigned t=0;t<45;++t){
            // Pass at speed; ambiguous; away; creeping with positions only; rolling with Doppler;
            // low-quality positions only; three isolated fixes; a slow roll with noisy Doppler.
            if(mode==6 && t%15)continue;
            int x=X+(mode==1?-64:mode==2?1800:mode==3 || mode==7?int(2*t):0),y=Y-(mode==1?9:0);
            r.epoch(t,x,y,mode==0?"65":mode==4?"2.2":mode==7?(t%4?"2.2":"0.8"):
                    mode==3 || mode==5 || mode==6 || mode==8?nullptr:"0",mode==5?"9":mode==8?"":"1.0");
        }
        r.poll(50000);Visit open;assert(!r.trip.meter.current_stop(open) && !r.trip.meter.visit_count);
    }
    // Measured arrival and departure remain timetable evidence on a locally loaded line.
    Rig border(book,places);border.line("Ponente");constexpr int VX=-105313,VY=-367562;
    auto id=places.locate(VX,VY,6).id;assert(id);
    for(unsigned t=0;t<=30;++t)border.epoch(t,VX+int(t%3)+6*std::max(0,int(t)-26),VY,t<4 || t>=26?"12":"0");
    assert(border.trip.meter.visit_count==1 && border.trip.meter.visits[0].station==id);
    assert(border.trip.events.n==2 && !border.trip.events.items[0].departure && border.trip.events.items[1].departure);
    auto local=border.trip.events.items[0].station;assert(places.canonical(local)==id &&
        std::string(border.tt.name(local))=="Ventimiglia" && border.trip.events.items[1].station==local);
}

static void slowStarts(Book& book,StationPlaces& places){
    // Use real NMEA parsing and a dated table. The receiver can advance its
    // clock while it repeats the same speed and position for 57 seconds.
    constexpr int X=-105313,Y=-367562;
    {
        Rig v(book,places);v.line("Ponente");
        for(unsigned t=0;t<=12;++t)v.epoch(t,X,Y,"0");
        v.epoch(13,X,Y,"8.4","3.5");v.epoch(14,X+3,Y,"8.5","3.5");
        v.epoch(17,X+16,Y,"13.8","3.5");v.poll(30000);
        auto& m=v.trip.meter;
        assert(m.visit_count==1 && !m.visits[0].departure_seen && !v.trip.events.n);
    }
    for(unsigned mode=0;mode<4;++mode){
        Rig r(book,places);r.line("Ponente");
        for(unsigned t=0;t<90;++t){
            bool rolling=t>=12 && t<70;
            int dx=mode==0?0:mode==1?int(t>12)*100:int(2.2f*(int(t)-12));
            r.epoch(t,X+(rolling?dx:0),Y,rolling?(t==17?nullptr:"3.7"):"0",mode==2?"10":"1");
            if(t==21)assert(!r.trip.events.n);
            if(t==22 && mode==3){
                assert(r.trip.events.n==1 && r.trip.events.items[0].departure);
                assert(r.trip.events.items[0].utc==dated("101226",12*3600000+12000));
                assert(r.trip.meter.visit_count==1 && r.trip.meter.visits[0].observed_ms()==12000);
            }
        }
        if(mode!=3){
            assert(!r.trip.events.n);
            auto& m=r.trip.meter;
            for(unsigned i=0;i<m.visit_count;++i)assert(!m.visits[i].departure_seen && !m.visits[i].arrival_seen);
            Visit v;assert(m.current_stop(v) && !v.arrival_seen);
        }
    }
}

static void sparseSpeed(Book& book,StationPlaces& places){
    Rig r(book,places);r.line("Giovi");
    for(unsigned t=0;t<=20;++t)r.epoch(t,-10000+10*int(t),10000,t%2?nullptr:"20");
    auto& m=r.trip.meter;assert(r.trip.speedFixes==11 && r.trip.positionFixes==10);
    assert(m.observed_ms==20000 && m.moving_ms==20000 && m.moving_quantile(50)==36);
    for(unsigned t=21;t<=30;++t)r.epoch(t,-10000+10*int(t),10000,t==30?"20":nullptr);
    assert(m.observed_ms==30000 && m.moving_ms==20000 && !m.visit_count);
}
static void midnight(){
    RideEpochs e;std::vector<RideReading> seen;auto commit=[&](RideReading r){seen.push_back(r);};
    RideReading r{86399500,UINT32_MAX-900,1796947199,-1,12,6,{}, {},false};e.push(r,commit);
    r.tod=500;r.tick+=1000;r.utc=0;r.kmh=NAN;e.push(r,commit);e.drain(r.tick+1200,commit);
    assert(seen.size()==2 && seen.back().utc==1796947200);
    // Late RMC for an emitted epoch can update the map clock, but cannot add another observation.
    r.kmh=1.5;r.utc=1796947200;e.push(r,commit);assert(seen.size()==2);
    r.tod+=10000;r.tick+=1000;r.kmh=NAN;r.utc=0;e.push(r,commit);e.drain(r.tick+1200,commit);
    assert(seen.size()==3 && !seen.back().utc);
}
int main(int argc,char** argv){
    midnight();assert(argc==3);auto blob=readFile(argv[1]),packed=readFile(argv[2]);StationPlaces places;
    assert(!places.begin(nullptr,0) && !places.begin(blob.data(),blob.size()-1));
    blob.back()^=1;assert(!places.begin(blob.data(),blob.size()));blob.back()^=1;
    assert(places.begin(blob.data(),blob.size()) && places.points()==1959);
    assert(fields.begin(packed.data(),packed.size()));Book book;assert(book.begin());
    audit(places);olten(book,places);genova(book,places);positions(book,places);guards(book,places);slowStarts(book,places);sparseSpeed(book,places);
    std::cout<<"Field NMEA replay: Olten 37 s, saved; Genova Bolzaneto 30 s; Spiez 25 s+, GGA only; border calls mapped to local IDs. "
             <<"Pass, crawl, tunnel, ambiguous platforms and poor fixes yielded zero visits.\n";
}
