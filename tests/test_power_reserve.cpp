// SPDX-License-Identifier: GPL-3.0-only
// The real shutdown and reserve binding, a fake H752 bus and memory-backed recording media.
#include "../firmware/atlas_pro/src/battery_reserve.h"
#include "../firmware/atlas_pro/src/ride_media.h"
#include "../firmware/atlas_pro/src/route_audit.h"
#include <cassert>
#include <cstdio>
#include <vector>

namespace badge {
struct Store {explicit Store(bool){}};
struct Bench {enum Phase {Idle,Test};Phase phase=Idle;};
enum class OffPage {Unknown,Battery,SaveError,SwitchError};
namespace phone::radio {bool active=false;void stop(){active=false;}}
struct CardInk {int frame,faces[3];};void drawOff(CardInk&){}
}
namespace device {
using namespace badge;
uint32_t ticks=10000;uint32_t millis(){return ticks;}
void word(int reg,unsigned value){Wire.gauge[reg]=value;Wire.gauge[reg+1]=value>>8;}
void charge(unsigned n){word(44,n);}
void usb(){Wire.charger[17]=128;}
h752::Sample battery;BatteryReserve reserve;Navigation nav;View& view=nav.view;
OffPage offAlert,offDrawn;Bench bench;
bool tripped=false,rail=true,testOwns=false,lowPower=false,redraw=false,historyOk=true;
unsigned sleeps=0,painted=0,switches=0,history=0,finishes=0;
enum Cable {Unplugged,WhileSaving,WhilePainting,Recovered,AfterCut} cable;
void delay(int){assert(Wire.charger[9]&32);++switches;if(cable==AfterCut)usb();}
struct {bool busy=false,parked=false;bool occupied(){return busy;}void park(){parked=true;}} ui;
int faces[3]{},frame=0;
struct {void paint(int){assert(ui.parked);++painted;if(cable==WhilePainting)usb();if(cable==Recovered)charge(8);}} screen;
void peripheralsOff(){rail=false;}
void peripheralsOn(){ui.parked=false;rail=true;}
void sleepNow(){assert(lowPower && !rail);++sleeps;}
void gpsPower(bool on){rail=on;}
void enduranceStop(const char*){rail=true;ui.parked=false;}
void selectView(View v){nav.enter(v);}
namespace rtc {void update(uint32_t){}}
struct {bool demo=false;bool active(){return demo;}} replay;
void toggleReplay(uint32_t){replay.demo=!replay.demo;}
struct Trip {ridebook::RideMeter meter{0};bool started=false;} trip;
void recordRide(int){assert(!replay.active());++finishes;trip.started=true;trip.meter.fix(ticks-100,48,0);}
struct {bool queued=false;void finish(void (*record)(int)){if(queued)record(0);queued=false;}} rideEpochs;
bool archiveRide(const ridebook::RideMeter& end){assert(end.elapsed_ms==ticks);++history;return historyOk;}
bool writeRide(Store&,const ridebook::RideMeter& end,RideCheckpoint* ck){
    assert(ck->capture(end,{1,12345,0,UINT32_MAX,0,"IR35"}));return archiveRide(end);
}
struct Flash {
    unsigned free=1000;
    bool room(unsigned n,unsigned keep=0)const{return free>=n+keep;}
    bool add(FlightRow){if(!free)return false;--free;return true;}
} flash;
struct Card {
    bool ok=true;unsigned calls=0;std::vector<FlightRow> rows;
    bool commit(uint32_t,const FlightRow* r,unsigned n){
        assert(rail && !replay.active());++calls;if(!ok)return false;
        rows.insert(rows.end(),r,r+n);if(cable==WhileSaving)usb();return true;
    }
} card;
RideMedia<Flash,Card> rideMedia(flash,card);FlightRow rows[FlightRow::BatchRows];
badge::card::RouteAudit routeAudit;
void flightCardTick(uint32_t now,bool safe,bool force){
    if(safe)routeAudit.drain(rideMedia);
    rideMedia.tick(now,safe,force);
}
void flightCardStatus(){}
void flushJourney(){flightCardTick(ticks,true,true);}
bool archiveWithoutFix(uint32_t now){assert(now==ticks);return true;}
FlightRow poseRecord(uint32_t tick,unsigned kind,unsigned pct){
    assert(!replay.demo && !rideEpochs.queued && !phone::radio::active);
    FlightRow r;r.boot=7;r.ms=tick;r.kind=kind;r.tod=pct;r.station=85001;return r;
}
#include "../firmware/atlas_pro/src/power_off_device.inc"

void reset(bool armed=true){
    Wire={};Wire.charger[20]=6;Wire.charger[3]=16;word(8,3400);word(10,8);word(12,uint16_t(-7));charge(15);
    ticks=10000;failWrite=false;reserve={};nav={};cable=Unplugged;lowPower=tripped=testOwns=false;
    trip=Trip{};historyOk=rail=true;rideEpochs.queued=false;ui={};replay.demo=false;card={};flash={};
    rideMedia.~RideMedia();new(&rideMedia) RideMedia<Flash,Card>(flash,card);rideMedia.start(7,rows,armed);
    sleeps=painted=switches=history=finishes=0;offAlert=offDrawn=OffPage::Unknown;
}
bool poll(){battery=h752::sample();return reserveTick(ticks);}
void thresholds(){
    reset();charge(16);assert(!poll());charge(15);ui.busy=true;assert(!poll());ui.busy=false;
    tripped=true;assert(!poll());tripped=false;Wire.charger[12]=1;assert(!poll());Wire.charger[12]=0;
    selectView(View::Overview);selectView(View::Menu);assert(poll() && view==View::Endurance);
    charge(14);assert(!poll() && view==View::Endurance && !lowPower);
    charge(17);assert(!poll());usb();assert(poll() && view==View::Overview);
    Wire.charger[17]=0;charge(15);assert(poll() && view==View::Endurance);
    selectView(View::Terrain);charge(7);assert(!poll() && view==View::Terrain); // BOOT override
    charge(18);assert(!poll());charge(15);assert(poll() && view==View::Endurance);
    reset();selectView(View::Endurance);charge(6);assert(!poll());usb();assert(!poll() && view==View::Endurance);
    reset();selectView(View::Endurance);replay.demo=true;
    assert(poll() && !replay.demo && view==View::Endurance && !reserve.automatic);
    reset();word(12,0);charge(5);assert(reserve.wakeForPower(ticks,h752::sample(),false));
    word(12,1);assert(!poll());word(12,0);charge(101);assert(!poll());charge(0);Wire.missing=true;assert(!poll());
    Wire.missing=false;Wire.charger[11]=4;assert(!poll() && !history && !painted && !card.calls);
    assert(!reserve.wakeForPower(ticks,h752::sample(),false));
}
void shutdown(const char* fixture){
    reset();assert(poll());rail=false;ui.parked=true;phone::radio::active=true;rideEpochs.queued=true;
    charge(5);cable=AfterCut;assert(poll());
    assert(history==1 && finishes==1 && card.calls==1 && card.rows.size()==3 && !rideMedia.pending);
    assert(card.rows[0].kind==22 && card.rows[0].tod==5 && card.rows[1].kind==23);
    if(fixture){
        auto f=fopen(fixture,"wb");assert(f);
        assert(fwrite(card.rows.data(),sizeof(FlightRow),card.rows.size(),f)==card.rows.size());
        assert(!fclose(f));
    }
    assert(switches==1 && !(Wire.charger[9]&32) && !sleeps && rail && !ui.parked);
    assert(trip.started && trip.meter.elapsed_ms==ticks-100); // the live meter stayed open
    for(auto at:{WhileSaving,WhilePainting,Recovered}){
        reset();charge(5);cable=at;replay.demo=true;rideEpochs.queued=true;historyOk=false;
        assert(poll() && !replay.demo && history==1 && card.rows.size()==3 && !switches && !sleeps);
        assert(painted==unsigned(at!=WhileSaving) && rail && trip.started);
    }
    reset();charge(0);card.ok=false;cable=AfterCut;rideEpochs.queued=true;
    assert(poll() && switches==1 && history==1 && rideMedia.localOnly==3 && !rideMedia.pending);
    reset(false);charge(4);rideEpochs.queued=true;cable=AfterCut;
    assert(poll() && switches==1 && history==1 && !card.calls && flash.free==1000);
    reset();charge(5);cable=AfterCut;assert(poll() && !history && card.rows.size()==1 && switches==1);
    reset();charge(5);cable=AfterCut;rideEpochs.queued=true;
    static FlightRow spool[routeAudit.Slots];
    routeAudit.buffer=spool;routeAudit.boot=7;
    FlightRow first;first.boot=7;first.kind=3;
    assert(rideMedia.add(first));flightCardTick(ticks,true,true);
    routeAudit.evidence(routeAudit.Launch,{},2,{});
    assert(poll() && switches==1 && !routeAudit.pending && card.rows.size()==5);
    assert(card.rows[1].audit() && card.rows[2].kind==22 && card.rows.back().kind==23);
    reset();charge(63);powerOff();assert(!painted);selectView(View::Power);powerOff();assert(!painted);
    offDrawn=OffPage::Battery;cable=AfterCut;powerOff();assert(painted==1 && switches==1 && !card.calls);
}
void recovery(){
    reset();charge(5);card.ok=false;flash.free=0;historyOk=false;rideEpochs.queued=true;
    assert(poll() && trip.started && sleeps==1 && !painted && !switches && lowPower && !rail && rideMedia.pending==3);
    ticks+=119999;assert(!poll() && !reserve.wakeForPower(ticks,h752::sample(),false) && history==1);
    ++ticks;assert(reserve.wakeForPower(ticks,h752::sample(),false));
    card.ok=true;cable=AfterCut;assert(poll() && !rideMedia.pending && card.rows.size()==6 && switches==1);
    reset();charge(5);failWrite=true;assert(poll() && sleeps==1 && !switches);
    usb();assert(reserve.wakeForPower(ticks,h752::sample(),false));poll();assert(rail && !lowPower);
    reserve.defer(UINT32_MAX-90000);assert(reserve.waiting(29998) && !reserve.waiting(29999));
}
}
int main(int argc,char** argv){
    device::thresholds();device::shutdown(argc>1?argv[1]:nullptr);device::recovery();
    puts("Reserve: BOOT, low charge, USB races, live trip, verified log, faults and retry passed.");
}
