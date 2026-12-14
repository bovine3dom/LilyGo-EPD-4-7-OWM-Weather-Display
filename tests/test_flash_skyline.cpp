// SPDX-License-Identifier: GPL-3.0-only
// Compile the actual field loop against a simulated receiver, UI, and flash map.
#ifndef H752_GNSS_LAB
#define H752_GNSS_LAB
#endif
#include "../firmware/atlas_pro/src/flash_skyline.h"
#include "../firmware/atlas_pro/src/sky_survey.h"
#include "../firmware/atlas_pro/src/nmea.h"
#include "../firmware/atlas_pro/src/raw_flight.h"
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../firmware/atlas_pro/src/card_skyline.h"
#include "../tools/ridebook/rail_radio.hpp"
#include <cassert>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <string>
#include <vector>

namespace badge {struct Bench {enum {Idle};int phase=Idle;};}
namespace {
badge::Bench bench;
badge::GnssSky sky;
badge::SkySurvey skySurvey;
badge::Terrain relief;
badge::FieldTrips regions;
ridebook::RailPortals portals;
ridebook::Timetable timetable;
ridebook::RailFusion railFusion;
ridebook::RailRadio radioTrack;
ridebook::RideSession trip;
ridebook::TunnelAnchor anchor;
struct {bool known=false;} gpsClock;
struct {bool busy=false;bool occupied(){return busy;}bool waiting(){return busy;}} ui;
struct {bool available(){return false;}} Serial1;
struct {bool active(){return false;}} replay;
struct {bool full=false;bool room(unsigned n,unsigned reserve)const{return !full && n==132 && reserve==12000;}} rideMedia;
uint32_t bootId=17,lastTick=0,lastFix=30000;
bool hasFix=true,testOwns=false,tripped=false,rail=true,lowPower=false,ecoActive=false,redraw=false;
enum class View {Rail,Endurance};View view=View::Rail;
bool receiverBusy(){return false;}
uint32_t micros(){static unsigned us=0;return us+=10;}
struct Estimate {
    field::Pose pose;bool shown;bool visible()const{return shown;}
    bool queried=false;ridebook::RailEstimate train{};struct {bool trace=false;const void* graph=nullptr;} axes{};
    badge::Location loc{};
} position;
using MapEstimate=Estimate;
namespace eur=badge::card;
// This replay uses the flash map. The SD branch must leave the bus idle.
constexpr bool sdOnly=false;
bool timedPath(){return false;}
struct Journey {
    eur::CardPassage passage;ridebook::RailRadio radio;
    void refreshWinner(){assert(false);}
};
Journey* cardRide=nullptr;
struct {
    eur::RideFiles rideFiles(){assert(false);return {};}
    void beginFrame(){assert(false);}
    void finish(badge::Terrain&){assert(false);}
} sdTerrain;
Estimate positionAt(uint32_t now){
    if(position.queried)position.train=railFusion.at(timetable,trip,anchor,now);
    return position;
}
std::vector<badge::FlightRow> rows;
void flightAdd(badge::FlightRow r){rows.push_back(r);}
#include "../firmware/atlas_pro/src/flash_skyline_device.inc"

void receive(std::string text,uint32_t now){
    badge::Nmea nmea;badge::NavFix fix;
    uint8_t sum=0;for(auto c:text)sum^=c;
    char end[8];snprintf(end,sizeof(end),"*%02X\r\n",sum);
    for(auto c:"$"+text+end)nmea.feed(c,now,fix,&sky);
}
void directions(){
    receive("GPGSV,1,1,03,02,46,071,15,04,22,056,,06,,,27,1",UINT32_MAX-900);
    receive("GPGSV,1,1,01,02,46,071,33,2",UINT32_MAX-900);
    receive("GNGSV,1,1,01,02,46,071,33",UINT32_MAX-900);
    unsigned seen=0;
    sky.directions(60,[&](unsigned group,unsigned sv,unsigned az,unsigned el,unsigned cn,bool blank){
        assert(!group && blank==(sv==4));++seen;
        if(sv==2)assert(az==71 && el==46 && cn==33);
        else if(sv==4)assert(az==56 && el==22 && !cn);
        else assert(sv==6 && az==361 && !el && cn==27);
    });
    assert(seen==3);
    sky.directions(1500,[](auto...){assert(false);});
    assert(sky.sample(1500).listed==3);
    sky={};
}
void ridge(){
    badge::ElevGrid g;assert(g.alloc());g.cell=96;g.n=128;
    badge::FlashHorizon h;
    for(int missing:{0,1,2}){
        h.begin(-4*96,-2*96);
        int x,y,steps=0;
        while(h.next(x,y)){
            assert(++steps<=16);
            g.x=x*g.Side;g.y=y*g.Side;
            for(int j=0;j<=g.n;++j)for(int i=0;i<=g.n;++i)
                g.z.get()[j*129+i]=g.y+j*96>=768?250:0;
            h.consume(x,y,(x==-1 && (missing==1?y==0:missing==2 && y==-1))?nullptr:&g);
        }
        if(!missing)assert(h.valid==72 && h.angles[0]>=43 && h.angles[0]<=48 && h.angles[36]==0);
        if(missing==1)assert(h.valid<72 && h.valid>0 && h.angles[0]==255 && h.angles[36]==0);
        if(missing==2)assert(!h.valid && steps==1);
    }
    h.begin(NAN,0);assert(!h.active);
}
void channelRows(std::ofstream& file){
    badge::SkyChannels capture;badge::FlightRow row;
    row.boot=8;row.ms=4341;
    capture.add(0,2,360,90,35,false);capture.add(1,65,361,0,0,true);
    for(unsigned i=3;i<15;++i)capture.add(0,i,i*10,i,0,false);
    capture.add(6,84,77,50,24,false);capture.add(1,256,50,40,0,true);
    for(int k=0;k<2;++k){
        assert(capture.more());
        auto r=capture.pop(row,16);
        assert(r.kind==16 && r.flags==1 && r.sigma==k && r.groups==2 && r.view==16 && r.listed==14);
        assert(r.ms==row.ms && r.boot==row.boot);
        r.crc=ridebook::record_crc((uint8_t*)&r,76);
        if(file.is_open())assert(file.write((char*)&r,sizeof(r)));
    }
    assert(!capture.more());
    capture.reset();
    for(unsigned j=0;j<90;++j)capture.add(0,j+1,60,30,1,false);
    for(int i=0;i<3;++i)assert(capture.more() && capture.pop(row,90).listed==39);
    assert(!capture.more());
}
void counts(const char* out){
    badge::FlashSkyline scan;scan.reset();
    for(unsigned i=0;i<2;++i){
        auto& s=scan.sites[i];s.valid=72;
        for(int k=0;k<72;++k)s.angles[k]=((k<4 || k>68)!=bool(i))?40:0;
    }
    scan.add(0,20,0);scan.add(180,20,30);scan.add(360,35,28,2);scan.add(0,90,25);
    scan.add(0,0,45);scan.add(361,25,30);scan.add(5,60,21,11);
    assert(scan.step(relief) && scan.n==4 && scan.forecasts==1);
    assert(scan.step(relief) && scan.result[0].clear==2 && scan.result[0].strongClear==2);
    assert(scan.result[0].blocked==1 && scan.result[0].silentBlocked==1);
    for(auto k:{1,3})assert(scan.result[k].strongClear==1 && scan.result[k].silentBlocked==1);
    assert(!scan.result[2].clear && !scan.result[2].blocked);
    ridebook::RailView view;view.count=3;std::fill_n(view.vote,3,0);
    // A near-horizon signal and a strong contrast in the opposite
    // direction contribute different amounts. Missing terrain is neutral.
    assert(scan.compare(scan.sites,view)==2 && view.vote[0]>0 && view.vote[1]<0 && !view.vote[2]);
    bool needed[72]{};
    assert(scan.rays(needed) && needed[71] && needed[0] && needed[1] && needed[36] && !needed[12]);
    badge::FlightRow r;r.tod=100;r.flags=5;r.line=0;r.chain=2500;
    scan.pack(r,900,5700,1200,5);
    assert(r.kind==15 && r.view==5 && r.line==0 && r.groups==1 && r.sigma==1 && r.listed==4);
    std::ofstream f;
    if(out){
        r.crc=ridebook::record_crc((uint8_t*)&r,76);
        f.open(out,std::ios::binary);assert(f.write((char*)&r,sizeof(r)));
    }
    channelRows(f);
}
using Bytes=std::vector<uint8_t>;
Bytes read(const std::string& path){
    std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};
}
// Give the terrain-updated distribution a later, synthetic passage through
// the real 1.77 km bore between Stans and Luzern. Predict the same passage
// from the timing prior alone to recover its likelihood independently.
void combined(uint32_t departure,int line){
    using namespace ridebook;
    auto control=trip;control.joint.n=0;++control.revision;
    RailRadio rf;RailFusion independent;
    auto skyLaw=trip.joint.find(trip.selected)->law(0);
    MotionLaw prior;
    for(int sec=3040;sec<=3200;sec+=5){
        auto at=departure+1000*sec;
        bool low=sec>=3070 && sec<3180;
        if(rf.sample(at,line,1,16,low?0:6,low?0:3,0)){
            independent.condition(timetable,control,{},at,rf,portals);
            railFusion.condition(timetable,trip,{},at,rf,portals);
        }
        if(sec!=3115 && sec!=3200)continue;
        assert((rf.latest().contrast>0)==low);
        auto only=control.joint.find(trip.selected),both=trip.joint.find(trip.selected);
        assert(only && only->reports==rf.count() && !only->views && both && both->reports==rf.count() && both->views==1);
        // P(i | sky,fade) is proportional to P(i | sky) P(i | fade) / P(i).
        float product[MotionLaw::Cells],sum=0;
        for(int i=0;i<MotionLaw::Cells;++i){
            product[i]=skyLaw.mass(i)*only->law(0).mass(i)/prior.mass(i);
            sum+=product[i];
        }
        auto old=railFusion.at(timetable,trip,{},at);
        for(int i=0;i<4;++i)railFusion.condition(timetable,trip,{},at,rf,portals);
        auto now=railFusion.at(timetable,trip,{},at);
        auto d=railFusion.current(timetable,trip,{},at);
        assert(d && d->n==1 && d->paths[0].reverse && d->median()==now.point.chain);
        assert(old.point.chain==now.point.chain && now.views==1 && now.reports==rf.count());
        float error=0,difference=0;
        for(int i=0;i<MotionLaw::Cells;++i){
            float actual=d->paths[0].law.mass(MotionLaw::Cells-1-i);
            error=std::max(error,fabsf(actual-product[i]/sum));
            difference+=fabsf(actual-only->law(0).mass(i));
        }
        assert(error<.00001f && difference>.001f);
        printf("GPS 11 + %s fade: max cell error %.8f; TV distance from tunnel only %.5f.\n",
               low?"partial":"complete",error,.5f*difference);
    }
}
// Use the measured GPS 11 direction and strength from the Engelberg
// return. Exercise both delay buttons at the recorded time. Add a
// simulated 20 s clock offset to test the informative terrain case.
void moving(const char* out){
    int line=-1;
    for(unsigned i=0;i<regions.count();++i)if(!strcmp(regions.title(i),"Engelberg"))line=i;
    assert(line>=0 && regions.open(line,timetable,nullptr,0));
    ridebook::RunKey key;
    for(int k=0;*timetable.label(k);++k)if(!strcmp(timetable.label(k),"IRLEX 2975") &&
        timetable.plan({k,20261212}).n)key={k,20261212};
    auto plan=timetable.plan(key);assert(plan.n>=2 && plan.clock(plan.dep(0))==14*3600+120);
    constexpr uint32_t t=1600000;
    float reference=0;
    for(int mode=0;mode<6;++mode){
        bool shifted=mode>0 && mode<5;
        radioTrack={};sky={};trip={};railFusion.reset();hasFix=false;
        ridebook::StationHint h;
        h.line=line;h.key=key;h.at=t-1527900-(shifted?20000:0);h.utcMs=1000*plan.dep(0);h.end=plan.n-1;
        h.delay=ridebook::DelayBand::choose(mode?2:0);
        trip.pin(key,h);
        auto before=railFusion.at(timetable,trip,anchor,t);
        auto prior=railFusion.current(timetable,trip,anchor,t);
        assert(prior && prior->n==1);
        auto original=prior->paths[0].law;
        position={regions.pose(line,before.point.chain,-1,0,field::Coasting),true,true};
        for(int i=10;i>=0;i-=5)radioTrack.sample(t-1000*i,line,1,6,1,1,0);
        receive("GPGGA,142730,,,,,0,00,99.9,,,,,,",t);
        receive("GPGSV,1,1,01,11,31,082,25",t);
        rideMedia.full=mode==2;
        rows.clear();
        ShadowTrial trial;trial.tick(lastTick=t);
        assert(trial.pending && trial.frozen && trial.panel.count>=2);
        if(mode==3)radioTrack.interrupt();
        if(mode==4)++trip.revision;
        sky={};
        while(trial.pending){
            lastTick+=40;
            assert(lastTick-t<4500);
            positionAt(lastTick);trial.tick(lastTick);
        }
        auto after=railFusion.at(timetable,trip,anchor,t);
        bool applied=mode!=3 && mode!=4;
        assert(after.views==unsigned(applied) && trip.joint.n==unsigned(applied));
        assert(!trip.started && !trip.position.utc && !trip.events.n && !trip.meter.visit_count);
        if(applied){
            // Test the change in odds at the two strongest contrasts.
            // A shadow can redistribute both tails with a stationary median.
            auto d=railFusion.current(timetable,trip,anchor,t);
            assert(d && d->n==1 && d->median()==after.point.chain);
            if(!mode)assert(fabsf(after.point.chain-before.point.chain)<1);
            else{
                auto& panel=trial.panel;
                auto bounds=std::minmax_element(panel.vote,panel.vote+panel.count);
                assert(*bounds.first<0 && *bounds.second>0);
                auto likelihood=[&](const float* vote){
                    auto& path=d->paths[0];
                    float site=panel.chain[vote-panel.vote];
                    for(int i=0;i<d->N;++i)if(.5f*(path.x[i]+path.x[i+1])==site){
                        return expf(trip.joint.find(key)->logGain())*path.law.mass(i)/original.mass(i);
                    }
                    assert(false);return 0.f;
                };
                assert(likelihood(bounds.first)<1 && likelihood(bounds.second)>1);
            }
            if(mode==1)reference=after.point.chain;
            if(mode==2)assert(reference==after.point.chain);
        }else assert(before.point.chain==after.point.chain);
        if(mode==1)combined(h.at,line);
        if(rideMedia.full){assert(rows.empty());continue;}
        assert(rows.size()==2 && rows[0].kind==16 && rows[1].kind==17);
        auto& r=rows[1];
        assert(r.ms==t && r.sigma==2 && r.listed==1 && r.flags==unsigned(applied));
        assert(r.age>0 && r.age<4500 && r.quality>=1 && r.quality<12);
        if(mode<=1 || mode==5){
            printf("GPS 11, %s: %u positions, %u angular contrasts, %.1f -> %.1f m, %d tiles.\n",
                   shifted?"+15 min, clock +20 s":mode?"+15 min":"on time",r.view,r.listed,before.point.chain,after.point.chain,r.quality);
            // Export the two observations at the recorded time.
            if(out && !shifted){
                r.crc=ridebook::record_crc((uint8_t*)&r,76);
                std::ofstream f(out,std::ios::binary|std::ios::app);
                assert(f.write((char*)&r,sizeof(r)));
            }
        }
    }
}
void binding(std::string app,const char* path,const char* out){
    auto b=read(app+"/travel.bin"),g=read(app+"/swiss.bin"),p=read(app+"/portals.bin");
    auto base=read(app+"/terrain.bin"),detail=read(path);
    ridebook::Timetable table;
    assert(regions.begin(b.data(),b.size()) && regions.open(0,table,nullptr,0));
    assert(portals.open(p.data(),p.size(),badge::mapCrc(b.data(),b.size()),badge::mapCrc(g.data(),g.size()),regions.count()));
    assert(relief.core.open({base.data(),base.size()}) && relief.detail.open({detail.data(),detail.size()}));
    float surface=-1,bore=-1;
    for(float s=2500;s<regions.length(0);s+=100){
        if(portals.at(0,s).kind==ridebook::RailPortals::Bore)bore=s;
        if(ShadowTrial::surface(0,s) && ShadowTrial::surface(0,s-2000) && ShadowTrial::surface(0,s+2000))surface=s;
    }
    assert(surface>0 && bore>0);
    position={regions.pose(0,bore,1,0,field::Coasting),true};
    ShadowTrial check;assert(!check.start(30000));
    position={regions.pose(0,surface,1,0,field::Coasting),true};
    receive("GPGSV,1,1,02,02,68,071,33,04,10,056,",30000);
    lastTick=30000;
    ui.busy=true;check.tick(lastTick);ui.busy=false;
    ecoActive=true;check.tick(lastTick);ecoActive=false;
    assert(!check.pending && !check.attempted && rows.empty());
    shadowTick(lastTick);
    position={};sky={}; // The train moves and all signals drop before the first tile.
    for(int i=0;i<60;++i){lastTick+=40;shadowTick(lastTick);shadowTick(lastTick+1);}
    assert(rows.size()==2 && rows[0].kind==16 && rows[0].listed==2 && rows[0].ms==30000);
    auto& r=rows.back();
    assert(r.ms==30000 && r.tod==0 && r.flags==5 && r.listed==2 && r.view==2 && r.kind==15);
    assert(r.quality>1 && r.quality<=24 && r.signal==72 && r.good==72 && r.used==72);
    assert(r.date==10u*(r.quality+2) && r.station==10 && !relief.grid.cached);
    hasFix=false;
    receive("GPGSV,1,1,01,02,46,071,27",60000);
    shadowTick(lastTick=60000);shadowTick(lastTick=60040);shadowTick(lastTick=60080);
    assert(rows.size()==4 && rows[2].kind==16 && rows.back().flags==0 && rows.back().x==INT32_MIN &&
           rows.back().listed==1 && !rows.back().signal && !rows.back().quality);
    position={regions.pose(0,bore,1,0,field::Coasting),true};hasFix=true;
    receive("GLGSV,1,1,01,65,22,121,36",90000);
    shadowTick(lastTick=90000);shadowTick(lastTick=90040);shadowTick(lastTick=90080);
    assert(rows.size()==5 && rows.back().kind==16 && rows.back().listed==1);
    moving(out);
}
}
int main(int argc,char** argv){
    assert(argc==3 || argc==4);
    directions();ridge();counts(argc==4?argv[3]:nullptr);binding(argv[1],argv[2],argc==4?argv[3]:nullptr);
    puts("Flash sky: live directions, missing terrain, controls, frozen sample and tile scheduling passed.");
}
