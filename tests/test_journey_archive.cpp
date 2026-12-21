// SPDX-License-Identifier: GPL-3.0-only
// g++ -std=c++17 -Itests/atlas_history tests/test_journey_archive.cpp -o /tmp/journeys && /tmp/journeys
#include <cstdlib>
#include <cstdint>
#include <fstream>
static void* ps_malloc(size_t n){return malloc(n);}
static uint32_t esp_random(){static uint32_t next=67;return ++next;}
#include "../firmware/atlas_pro/src/journey_tape.h"
#include "../firmware/atlas_pro/src/journey_playback.h"
using namespace badge;
using namespace badge::history;
static void batch(Index& track,unsigned file,unsigned start,unsigned n){
    char path[44];snprintf(path,sizeof(path),"FIELDLOG/00000007/%08X.RID",file);
    std::ofstream out(path,std::ios::binary);
    for(unsigned i=start;i<start+n;++i){
        FlightRow rows[2];auto& r=rows[0];r.kind=r.Forecast;r.flags=4;r.boot=7;r.ms=i*15000;r.x=i;r.y=-int(i);r.groups=1;r.run=1;
        auto& p=rows[1];p.kind=p.Points;p.boot=r.boot;p.ms=r.ms;p.sigma=0;p.groups=1;p.listed=1;
        float dots[]={float(i),-float(i),1.f};memcpy((uint8_t*)&p+16,dots,sizeof(dots));
        for(auto& row:rows)row.crc=ridebook::record_crc((uint8_t*)&row,76);
        track.batch(7,file,unsigned(out.tellp()),rows,2);out.write((char*)rows,sizeof(rows));
    }
}
static void phoneSky(){
    for(unsigned n:{0u,1u,13u,14u,128u}){
        phone::Sky s;s.at=UINT32_MAX-20;s.n=n;
        for(unsigned i=0;i<n;++i){
            auto& r=s.rays[i];r={uint8_t(i),uint8_t(1+i%90),uint8_t(i%43)};
            s.seen+=r.cn!=0;s.gl+=r.cn && i%2;s.good+=r.cn>=25;
        }
        FlightRow records[10];unsigned count=0;
        phone::SurveyPart::write(15,100,77,s,n!=0,[&](const FlightRow& r){records[count++]=r;});
        assert(count==phone::SurveyPart::size(n) && count<=10);
        phone::SurveyBuffer buffer;Inputs decoder;Input event;
        for(unsigned j=0;j<count;++j){
            assert(decoder.read(records[j],event) && event.kind==Input::Survey && !event.utc);
            assert(event.when==100 && buffer.take(event.survey)==(j+1==count));
        }
        auto& got=buffer.sky;
        assert(got.n==n && got.seen==s.seen && got.good==s.good && got.gl==s.gl && got.at==s.at);
        assert(!memcmp(got.rays,s.rays,n*sizeof(s.rays[0])) && buffer.terrain()==(n!=0));
        if(count>1){
            assert(!buffer.take(event.survey));
            for(auto field:{&FlightRow::tod,&FlightRow::boot,&FlightRow::ms}){
                assert(decoder.read(records[0],event) && !buffer.take(event.survey));
                auto mixed=records[1];++(mixed.*field);
                assert(decoder.read(mixed,event) && !buffer.take(event.survey));
                assert(!buffer.next);
            }
        }
        records[0].listed=129;assert(!decoder.read(records[0],event));
    }
}
static void chronology(){
    Timeline clock;clock.start(1000,4000);clock.rate=0;
    FlightRow r;r.ms=6000;r.utc=100000;r.station=65432;r.x=10;r.y=45;r.flags=4;
    Inputs read;Input e;
    for(unsigned type:{11,18,24,25}){r.kind=type;assert(!read.read(r,e));}
    r.kind=4;r.flags=2;assert(!read.read(r,e)); // automatic match
    FlightRow sky;sky.kind=16;sky.flags=1;sky.ms=5100;sky.listed=14;sky.groups=2;
    sky.sigma=1;assert(!read.read(sky,e)); // missing first part
    sky.sigma=0;sky.tod=2|(210<<8)|(35<<17)|(31<<24);
    assert(!read.read(sky,e));sky.sigma=1;
    sky.tod=4|(200<<8)|(42<<17)|(127<<24);assert(read.read(sky,e));
    assert(e.kind==Input::Directions && e.channels.n==14 && e.tod==5100);
    unsigned n=0;e.channels.each([&](unsigned az,unsigned el,unsigned cn){
        assert((!n && az==210 && el==35 && cn==31) || (n==1 && az==200 && el==42 && !cn));++n;
    });assert(n==2);
    r.kind=2;r.flags=4;r.groups=3;
    assert(read.read(r,e) && e.kind==Input::Radio && !e.x && !e.choice.run);
    clock.advance(2999,false);assert(!clock.due(e) && !clock.utc());
    clock.advance(3000,false);assert(clock.due(e) && clock.utc()==r.utc);
    r.kind=19;r.flags=27;r.ms=7000;r.utc=99801;r.age=200000;
    float radius=3080;memcpy(&r.prior,&radius,sizeof(radius));
    assert(!read.read(r,e)); // history on its own cannot set the clock
    r.kind=1;r.flags=64;r.ms-=r.age;r.x=r.y=33;r.speed=-1;
    assert(!r.motionQuality().present());
    r.chain=-1;r.motionQuality({73,118});
    assert(r.chain<0 && (r.flags&4));
    assert(read.read(r,e) && e.kind==Input::Fix && e.flags==65 && e.when==7000 && e.age==200000);
    assert(e.phoneRadius==radius && e.x==10 && e.y==45 && !e.choice.run);
    assert(e.uncertainty.speed==73 && e.uncertainty.bearing==118);
    auto legacy=r;legacy.flags=64;assert(!legacy.motionQuality().present());
    legacy.chain=40;legacy.motionQuality({1,1});
    assert(legacy.chain==40 && !legacy.motionQuality().present());
    clock.advance(4001,true);assert(!clock.due(e));
    clock.advance(5001,false);assert(clock.due(e) && clock.utc()==100001);
    ProviderLocation p{99801012,uint32_t(7500-200000),131,510123456,-30012345,1250,true};
    auto row=p.record(1,7500,888,true);
    assert(read.read(row,e) && e.kind==Input::Provider && !e.utc && e.when==7500);
    assert(e.provider.sample==131 && e.provider.tick==p.tick && e.provider.utcMs==p.utcMs && e.provider.cached);
    assert(e.provider.radius==p.radius && e.provider.lat==p.lat && e.provider.lon==p.lon);
    assert(!read.read(p.record(1,7600,889,false),e));
    row.chain=1000;assert(!read.read(row,e));row.chain=0;row.prior=0;assert(!read.read(row,e));
    r.ms=27000;r.kind=13;r.utc=0;r.age=19000;
    assert(read.read(r,e) && !clock.due(e));clock.advance(6001,false);
    assert(clock.due(e) && clock.tick==27000 && clock.utc()==100021);
    clock.paused=true;clock.advance(14001,false);assert(!clock.due(e) && clock.tick==27000);
    clock.paused=false;clock.skip=Timeline::NextTrain;
    r.kind=2;r.flags=4;r.ms=32000;assert(read.read(r,e) && clock.due(e) && clock.skip);
    r.kind=4;r.flags=1;r.ms=38000;assert(read.read(r,e) && clock.due(e) && !clock.skip && e.choice.run==65432);
}
static Window example(){
    return {{"Nice-Ville",4370400,726000,1800000000,UINT32_MAX-999,Station::Timetable},
            {"Shanklin",5063000,-118000,1800000005,4000,Station::Measured}};
}
static void endpoints(){
    Edges edges;
    FlightRow r;r.kind=1;r.ms=1000;r.utc=24500;edges.add(r);
    r.kind=24;r.station=12;r.date=3;r.line=1;r.flags=5;r.ms=100000;edges.add(r);
    assert(!edges.last.known() && edges.end==1000);
    r.kind=2;r.ms=2000;r.line=-3;r.flags=2;edges.add(r);assert(edges.origin().run==12);
    r.kind=4;r.flags=1;r.station=14;edges.add(r);r.station=15;edges.add(r);
    assert(edges.origin().pinned && edges.origin().run==15);
    r.ms=3000;r.utc=24502;r.flags=64;edges.add(r);
    r.kind=2;r.flags=2;r.station=16;edges.add(r);assert(edges.last.run==15);
    r.kind=4;r.flags=96;edges.add(r);r.flags=32;edges.add(r);
    r.ms=5000;r.utc+=2;r.flags=17;r.station=0;r.line=-4;r.delay=600;edges.add(r);
    assert(edges.origin().run==15 && edges.origin().until==24502 && edges.last.run==0 && edges.last.known());
    assert(edges.last.lag==600 && edges.last.table==1 && edges.last.at(24502)==3000);
    r.ms=1000;r.utc-=4;r.kind=1;edges.add(r);assert(edges.last.until==24504); // delayed cache
    auto w=example();assert(w.valid());
    for(unsigned rate=0;rate<5;++rate){
        Timeline c;c.window(w);c.start(0,w.from.tick-1000);c.rate=rate;
        Input e{};e.kind=Input::Radio;e.utc=w.from.utc-1;e.when=w.from.tick-1000;
        assert(c.due(e) && c.priming);
        e.utc+=3;e.when+=3000;
        assert(!c.due(e) && !c.priming && c.tick==w.from.tick && c.utc()==w.from.utc);
        c.advance(1,false);assert(!c.due(e));
        c.advance(2001,false);assert(c.due(e));
        e.when=w.to.tick;e.utc=w.to.utc;c.advance(5001,false);assert(c.due(e));
        e.when+=7200000;e.utc+=7200;e.kind=Input::Wake;e.age=7200000;
        assert(!c.due(e) && c.finished && c.tick==w.to.tick && c.utc()==w.to.utc);
    }
    Timeline c;c.window(w);c.start(0,w.from.tick);Input e{};e.kind=Input::Radio;e.when=w.from.tick;e.utc=w.from.utc;
    assert(c.due(e));e.when=w.to.tick+1000;e.utc+=6;
    assert(!c.due(e) && !c.priming);c.skip=Timeline::NextTrain;
    assert(!c.due(e) && c.finished && !c.skip && c.utc()==w.to.utc);
    w.from.name[39]='?';assert(!w.valid());
}
static void opening(){
    auto w=example();w.from.tick=5000;w.to.tick=10000;
    Timeline c;c.window(w);c.start(UINT32_MAX-400,w.from.tick-10000);
    assert(c.catchingUp() && c.progress()==0 && !c.showOpening(398) && c.showOpening(399));
    Input e;e.kind=Input::Radio;e.when=0;
    assert(c.due(e) && c.progress()==50);
    playKey(c,{Tap::Player,1});e.when=4999;
    assert(c.paused && !c.catchingUp() && !c.due(e) && c.progress()==50);
    playKey(c,{Tap::Seek,6});
    assert(c.catchingUp() && c.due(e) && c.progress()==99);
    e.when=5500;
    assert(!c.due(e) && !c.showOpening(5000) && c.catchingUp() && c.tick==5000);
    e.kind=Input::Rider;e.flags=1;assert(c.due(e) && !c.catchingUp());
}
static void streaming(){
    // Retry a failed second file in a batch. Split a phone pair over a
    // refill. The first complete block contains only verified model outputs.
    fs::create_directories("FIELDLOG/00000008");
    const char* first="FIELDLOG/00000008/00000001.RID";
    const char* second="FIELDLOG/00000008/00000002.RID";
    constexpr unsigned page=Reader::Block;
    auto emit=[](std::ofstream& f,FlightRow r){
        auto p=reinterpret_cast<const uint8_t*>(&r);
        r.crc=~Import::update(~0u,p,76);
        assert(r.crc==ridebook::record_crc(p,76));
        f.write((char*)&r,sizeof(r));
    };
    FlightRow r;r.boot=8;r.ms=9000;r.kind=r.Forecast;
    {
        std::ofstream f(first,std::ios::binary);
        for(unsigned i=0;i<16*page;++i)emit(f,r);
        r.kind=2;
        for(unsigned i=0;i<4*page;++i){r.ms=10000+i;emit(f,r);}
    }
    auto write=[&](bool corrupt){
        std::ofstream f(second,std::ios::binary);
        r.kind=2;
        for(unsigned i=0;i<page-1;++i){r.ms=10000+4*page+i;emit(f,r);}
        r.kind=19;r.flags=27;r.utc=123456;r.ms=12000;r.x=10;r.y=45;r.age=5000;
        float radius=101;memcpy(&r.prior,&radius,sizeof(radius));
        if(corrupt)f.write((char*)&r,sizeof(r));else emit(f,r);
        r.kind=1;r.flags=64;r.ms-=r.age;r.x=r.y=33;emit(f,r);
        r.kind=2;r.ms=13000;emit(f,r);
    };
    Sources s;s.add(8,1,0,20*page);s.add(8,2,0,page+2);
    Tape tape;assert(tape.open(s));
    assert(tape.fill(".") && tape.empty() && !tape.ended());
    write(true);assert(!tape.fill(".") && tape.empty() && tape.rows==16*page);
    write(false);
    for(unsigned pass=0;pass<2;++pass){
        if(pass){tape.restart();assert(!tape.fills && !tape.rows);}
        unsigned count=0;
        while(!tape.ended()){
            assert(tape.fill("."));
            while(!tape.empty()){
                const auto& e=tape.peek();tape.consume();
                if(count==5*page-1){
                    assert(e.kind==Input::Fix && e.flags==65 && e.when==12000 && e.age==5000);
                    assert(e.phoneRadius==101 && e.x==10 && e.y==45);
                }else assert(e.kind==Input::Radio && e.when==(count==5*page?13000:10000+count));
                ++count;
            }
        }
        assert(count==5*page+1 && tape.fills==3 && tape.rows==21*page+2);
    }
}
static void imported(const char* root){
    fs::current_path(root);Header h;Snapshot s;unsigned count;
    assert(Files::get(".",0,h,count) && count && h.frames);
    unsigned visible=0,partial=0,points=0;
    for(unsigned i=0;i<h.frames;++i){
        assert(Files::frame(".",h,i,s));
        visible+=bool(s.h.flags&4);partial+=bool(s.h.flags&2);
        s.each([&](float,float,float){++points;});
    }
    assert(visible==h.visible);
    if(h.sources.valid()){
        Tape tape;assert(tape.open(h.sources));
        unsigned n[Input::Kinds]{},cached=0;uint32_t prev=0;
        while(!tape.ended()){
            assert(tape.fill("."));
            while(!tape.empty()){
                auto& e=tape.peek();
                if(!prev || e.kind==Input::Rider || (e.kind==Input::Fix && !n[e.kind]))
                    printf("Input %u at %u utc %u age %u selection %d %u %u flags %u delay %d relation %d\n",
                        unsigned(e.kind),e.when,e.utc,e.age,e.choice.table,e.choice.run,e.choice.day,e.flags,e.choice.delay,e.choice.relation);
                if(prev)assert(int32_t(e.when-prev)>=0);
                prev=e.when;++n[e.kind];cached+=e.kind==Input::Fix && (e.flags&1);
                tape.consume();
            }
        }
        printf("Inputs: %u fixes (%u historical) %u reports %u rider choices %u wakes %u clocks %u skies\n",
            n[0],cached,n[1],n[2],n[3],n[4],n[5]);
    }
    printf("RTJ1: %u frames, %u positions, %u partial, %u weighted samples\n",h.frames,visible,partial,points);
}
int main(int argc,char** argv){
    if(argc==5){
        fs::current_path(argv[1]);
        auto read=[&](Import& a,uint32_t expected){
            std::ifstream f("summary.bin",std::ios::binary);f.read((char*)a.raw,sizeof(a.raw));a.length=f.gcount();
            return a.scan(".",std::stoul(argv[2],nullptr,16),std::stoul(argv[3]),expected,[]{});
        };
        auto token=std::stoul(argv[4],nullptr,16);
        Import wrong;assert(!read(wrong,token^1));
        Import a;assert(read(a,token) && a.index.sources.valid() && a.save(".",token));
        auto seq=a.h.sequence;assert(seq && a.save(".",token) && seq==a.h.sequence);
        imported(".");return 0;
    }
    if(argc==2){imported(argv[1]);return 0;}
    chronology();endpoints();phoneSky();opening();
    auto old=fs::current_path();char temp[]="/tmp/ride-XXXXXX";assert(mkdtemp(temp));fs::current_path(temp);
    streaming();fs::create_directories("FIELDLOG/00000007");Header h;unsigned count;
    assert(Files::get(".",0,h,count) && !count);
    Index track;batch(track,1,1,250);batch(track,2,251,50);
    assert(track.visible==300 && track.size()==300);
    Tape tape;assert(tape.open(track.sources) && tape.fill(".") && tape.ended()); // no inputs from forecasts
    Reader reader;uint32_t at=0;
    assert(reader.read(".",7,2,at,0,[](const FlightRow&,uint32_t off){return off<99*sizeof(FlightRow);}) && at==0);
    Edges catalog;assert(reader.catalog(".",track.sources,catalog,[]{}));assert(!catalog.dated);
    assert(tape.open(track.sources,example()));tape.clock.priming=false;tape.clock.rate=4;tape.restart();
    assert(tape.clock.priming && tape.clock.rate==4 && tape.clock.lastTick==example().to.tick);
    MeasuredStops stops;stops.n=1;strcpy(stops.names[0],"Lausanne");stops.visits[0]={123,4000,34000,true,false};
    ridebook::RideMeter end;end.elapsed_ms=40000;
    auto save=[&](unsigned i){return Files::save(".",track,end,{0,1800000000+i,0,UINT32_MAX,0,"Train"},stops,i,h);};
    assert(save(1));track.reset();assert(!track.visible && !track.size());
    shortWrite=true;assert(!save(2));shortWrite=false;badRead=true;assert(!save(2));badRead=false;
    badRename=true;assert(!save(2));badRename=false;
    track.window=example();for(unsigned i=2;i<=14;++i)assert(save(i));
    assert(Files::get(".",0,h,count) && count==14 && !h.frames && h.window.valid());
    Window cached;assert(!Files::cached(".",h,cached));
    shortWrite=true;assert(!Files::cache(".",h,h.window));shortWrite=false;
    assert(!Files::cached(".",h,cached) && Files::get(".",0,h,count));
    // Deleting an exported file leaves a gap. All older rides still open.
    fs::remove("RAILTRIP/00000003.TRJ");
    assert(Files::get(".",12,h,count) && count==13 && h.sequence==1 && h.frames==300);
    assert(!h.window.valid() && Files::cache(".",h,example()) && Files::cached(".",h,cached));
    assert(cached.valid() && !strcmp(cached.to.name,"Shanklin"));
    h.crc^=1;assert(!Files::cached(".",h,cached));h.crc^=1;
    assert(!Files::cache(".",h,example())); // original cache and summary stay intact
    ridebook::SavedRide ride;memcpy(ride.bytes,h.summary,sizeof(ride.bytes));
    assert(!strcmp(h.names[0],"Lausanne") && ride.visit(0).observed_ms()==30000 && !ride.visit(0).departure_seen);
    Snapshot s;
    for(unsigned i:{299,0,255,256,249,250}){
        assert(Files::frame(".",h,i,s) && s.h.x==int(i+1));unsigned n=0;
        s.each([&](float x,float y,float p){++n;assert(x==i+1 && y==-x && p==1);});assert(n==1);
    }
    assert(!Files::frame(".",h,300,s));
    fs::resize_file("FIELDLOG/00000007/00000002.RID",sizeof(FlightRow));
    assert(!Files::frame(".",h,250,s) && Files::frame(".",h,249,s));
    badRead=true;assert(!Files::get(".",12,h,count));badRead=false;
    assert(hit(View::History,342,59,0,1).tap==Tap::ReplayRide && hit(View::History,342,59,0,0).tap==Tap::None);
    assert(hit(View::Playback,270,905,0,0).tap==Tap::Player && hit(View::Playback,270,370,0,0).tap==Tap::Seek);
    fs::current_path(old);fs::remove_all(temp);puts("14 journeys, torn writes, missing ID, stop names, replay seeks, corrupt snapshots and touch controls passed");
}
