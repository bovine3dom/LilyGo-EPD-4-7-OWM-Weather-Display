// SPDX-License-Identifier: GPL-3.0-only
// g++ -std=c++17 -Itests/atlas_history tests/test_journey_archive.cpp -o /tmp/journeys && /tmp/journeys
#include <cstdlib>
#include <cstdint>
#include <fstream>
static void* ps_malloc(size_t n){return malloc(n);}
static uint32_t esp_random(){static uint32_t next=67;return ++next;}
#include "../firmware/atlas_pro/src/journey_tape.h"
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
    assert(read.read(r,e) && e.kind==Input::Fix && e.flags==65 && e.when==7000 && e.age==200000);
    assert(e.phoneRadius==radius && e.x==10 && e.y==45 && !e.choice.run);
    clock.advance(4001,true);assert(!clock.due(e));
    clock.advance(5001,false);assert(clock.due(e) && clock.utc()==100001);
    r.ms=27000;r.kind=13;r.utc=0;r.age=19000;
    assert(read.read(r,e) && !clock.due(e));clock.advance(6001,false);
    assert(clock.due(e) && clock.tick==27000 && clock.utc()==100021);
    clock.paused=true;clock.advance(14001,false);assert(!clock.due(e) && clock.tick==27000);
    clock.paused=false;clock.skip=Timeline::NextTrain;
    r.kind=2;r.flags=4;r.ms=32000;assert(read.read(r,e) && clock.due(e) && clock.skip);
    r.kind=4;r.flags=1;r.ms=38000;assert(read.read(r,e) && clock.due(e) && !clock.skip && e.choice.run==65432);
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
    chronology();
    auto old=fs::current_path();char temp[]="/tmp/ride-XXXXXX";assert(mkdtemp(temp));fs::current_path(temp);
    fs::create_directories("FIELDLOG/00000007");Header h;unsigned count;
    assert(Files::get(".",0,h,count) && !count);
    Index track;batch(track,1,1,250);batch(track,2,251,50);
    assert(track.visible==300 && track.size()==300);
    Tape tape;assert(tape.open(track.sources) && tape.fill(".") && tape.ended()); // no inputs from forecasts
    Reader reader;uint32_t at=0;
    assert(reader.read(".",7,2,at,0,[](const FlightRow&,uint32_t off){return off<99*sizeof(FlightRow);}) && at==0);
    MeasuredStops stops;stops.n=1;strcpy(stops.names[0],"Lausanne");stops.visits[0]={123,4000,34000,true,false};
    ridebook::RideMeter end;end.elapsed_ms=40000;
    auto save=[&](unsigned i){return Files::save(".",track,end,{0,1800000000+i,0,UINT32_MAX,0,"Train"},stops,i,h);};
    assert(save(1));track.reset();assert(!track.visible && !track.size());
    shortWrite=true;assert(!save(2));shortWrite=false;badRead=true;assert(!save(2));badRead=false;
    badRename=true;assert(!save(2));badRename=false;
    for(unsigned i=2;i<=14;++i)assert(save(i));
    assert(Files::get(".",0,h,count) && count==14 && !h.frames);
    // Deleting an exported file leaves a gap. All older rides still open.
    fs::remove("RAILTRIP/00000003.TRJ");
    assert(Files::get(".",12,h,count) && count==13 && h.sequence==1 && h.frames==300);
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
