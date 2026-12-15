// SPDX-License-Identifier: GPL-3.0-only
// Run the actual H752 binding with a clock, wake sources and peripheral switches on the host.
#include "../firmware/atlas_pro/src/endurance.h"
#include "../firmware/atlas_pro/src/power_trace.h"
#include "../firmware/atlas_pro/src/receiver_link.h"
#include "../firmware/atlas_pro/src/receiver_aid.h"
#include "../firmware/atlas_pro/src/gnss_probe.h"
#include "../firmware/atlas_pro/src/ride_flight.h"
#include <cassert>
#include <ctime>
#include <cstdio>
#include <vector>
namespace {
uint32_t ticks=1000,lastPower=1000,timerMs=0;uint32_t millis(){return ticks;}
constexpr int ESP_OK=0,ESP_FAIL=-1,GPIO_NUM_0=0,ESP_PD_DOMAIN_VDDSDIO=1,ESP_PD_OPTION_ON=1,ESP_SLEEP_WAKEUP_TIMER=4,ESP_SLEEP_WAKEUP_EXT0=2;
constexpr int INPUT=1,INPUT_PULLUP=2,OUTPUT=3,LOW=0,HIGH=1,FALLING=2,SERIAL_8N1=0;
using esp_err_t=int;bool ext=false,down=false,hit=false,reject=false,failStart=false,stray=false;int cause=0,pwm=50;unsigned naps=0;
int esp_sleep_pd_config(int,int){return ESP_OK;}int esp_sleep_enable_ext0_wakeup(int,int){ext=true;return ESP_OK;}
int esp_sleep_enable_timer_wakeup(uint64_t us){if(reject)return ESP_FAIL;timerMs=us/1000;return ESP_OK;}
void esp_sleep_disable_wakeup_source(int s){if(s==ESP_SLEEP_WAKEUP_TIMER)timerMs=0;else ext=false;}
int esp_sleep_get_wakeup_cause(){return cause;}void rtc_gpio_pullup_en(int){}void rtc_gpio_pulldown_dis(int){}void rtc_gpio_deinit(int){}
bool rxLow=false;
int digitalRead(int pin){return pin==44?!rxLow:!down;}
int modes[49]{},levels[49]{};
void digitalWrite(int pin,int value){
    assert(pin!=21);
    if(pin==13 || pin==14)assert(modes[12]==OUTPUT && levels[12]==HIGH && value==LOW);
    levels[pin]=value;
}
void pinMode(int pin,int mode){assert(pin!=21 || mode==INPUT);modes[pin]=mode;}
void analogWrite(int,int duty){pwm=duty;}void ledcDetachPin(int){}
enum class View {Terrain,Endurance};View view=View::Endurance;
bool ecoActive=false,hasFix=true,rail=true,tripped=false,lowPower=false,testOwns=false,redraw=false,retryPage=false,manualClear=false,refreshDue=false,splash=false,busy=false;
int baud=9600;uint32_t baudAt=0;bool receiverBusy(){return busy;}
struct {template<class... A>void printf(const char*,A...){}void println(const char*){}} Serial;
namespace rtc {void wake(){}}
namespace badge_eco::phone::radio {bool active=false;}
bool pinsReleased=false;
namespace btst {struct Peripherals{
    static void deselect(){pinsReleased=false;}
    static void releasePins(){
        assert(!rail);pinsReleased=true;
        pinMode(12,INPUT_PULLUP);for(auto p:{13,14,21})pinMode(p,INPUT);
    }
};}
namespace badge_eco {using ::badge::ReceiverLink;using ::badge::ReceiverProbe;}
::badge::ReceiverAid receiverAid;
::badge::ReceiverWindow rxWindow;::badge::ReceiverLink rxLink;::badge::ReceiverProbe rxProbe;
struct {bool on=true,pending=false;unsigned restarts=0;
    size_t print(const char* s){assert(on && rail && !pending && !strcmp(s,"$PCAS10,0*1C\r\n"));++restarts;return strlen(s);}
    int available(){return pending;}void begin(int,int,int,int){on=true;}void end(){on=false;}void setRxBufferSize(unsigned){}} Serial1;
struct {bool on=true;unsigned up=0;void setIdleTimeout(int){}void powerOff(){on=false;}void powerOn(){on=true;++up;}} screen;
struct {bool parked=false,touch=true;bool occupied(){return false;}bool waiting(){return false;}void touchEnabled(bool on){touch=on;}
    bool tryNap(){assert(!parked);return parked=true;}void resumeNap(){assert(parked);parked=false;}bool clearIdle(){return true;}} ui;
struct {bool asleep=false;void begin(){asleep=false;}void sleep(){asleep=true;}} touch;
struct {int duty(){return 50;}} light;struct {int count=0;void begin(bool,uint32_t){++count;}} boot;
struct {bool active(){return false;}} replay;struct {unsigned synced=1,pending=0,errors=0;bool room(unsigned=1){return true;}} rideMedia;
struct {bool idle=true;bool closed()const{return idle;}} sdTerrain;
struct {int fault=0,soc=90,mv=3860,timer=0,ma=uint16_t(-7);} battery;
namespace h752 {enum class Supply {Battery,Usb,Unknown};Supply src=Supply::Battery;Supply supply(decltype(battery)&){return src;}
constexpr int Gauge=2;int readReg(int,int,int){return 1400;}}
struct {uint32_t id=0;} placeFake;
struct {bool started=true,inGap=false;uint32_t lastAt=0;decltype(placeFake) place;void pause(uint32_t){inGap=true;}
    struct Train{int run=2;uint32_t date=20261212;};Train displayTrain(){return {};}Train reference(){return {};}} trip;
struct {int active(){return 4;}} regions;struct {bool atStation(){return false;}bool independent(){return false;}} seat;
struct {int station=0;uint32_t at=0;int sigma=10;struct{unsigned utc=1;} fix;} anchor;
struct {bool known=true;} gpsClock;struct {uint32_t at=0;int kmh(uint32_t){return -1;}} measuredSpeed;struct {float scale=40;} displayed;
struct F {bool ok=true,platform=false;float chain=0;int dir=1,next=2;};struct MapEstimate {bool visible()const{return true;}bool speedKnown=true;
    struct {F point;bool pastEnd=false;float positionSpread=12,speedSpread=2;} train;struct{struct{float x=0,y=0;}p;float v=24;}pose;};
MapEstimate positionAt(uint32_t t){MapEstimate m;m.pose.p.x=t*.024f;m.train.point.chain=m.pose.p.x;return m;}
struct {} timetable;struct {template<class... A>F ahead(A&&...){return {};}} railFusion;
namespace ridebook_eco {struct RailPortals{enum{Unknown,Open,Bore};};enum class RFLevel {Weak,Strong};RFLevel reception(int,int,int,int,int){return RFLevel::Strong;}}
struct {enum {Open=1,Bore=2};struct Span {float lo=0,hi=1000000;unsigned kind=1;};Span at(int,float)const{return {};}} portals;
struct FakeRide {unsigned gaps=0;void gap(){++gaps;}} card,*cardRide=&card;
bool cardEndurance(::badge::eco::Scene&,::badge::eco::Policy&,uint32_t){return false;}
struct {struct S{int systems=1,over25=3,signal=5,listed=5,quality=1;};S sample(uint32_t){return {};}} sky;
namespace badge_eco {namespace eco=::badge::eco;using ::badge::Bench;}
::badge::Bench bench;bool failOff=false;
::badge::eco::Policy ecoPolicy;unsigned flushed=0,finishes=0,onCalls=0,shows=0;
bool gpsPower(bool on){if(!on && failOff)return false;rail=on;onCalls+=on;receiverAid={};receiverAid.powered=ticks;return true;}
struct {bool measuredGga=false;int used=0;uint32_t lastGood=0;} nmea;
struct {} batch,fixTicks;
void recordRide(int){}struct{void finish(void(*)(int)){++finishes;}}rideEpochs;
void flightCardTick(uint32_t,bool safe,bool force){assert(safe && force && rail);++flushed;}
std::vector<::badge::FlightRow> logRows;::badge::FlightRow flightBase(uint32_t t,unsigned k){::badge::FlightRow r;r.ms=t;r.kind=k;return r;}
void flightAdd(::badge::FlightRow r){logRows.push_back(r);}
void clearComplete(){}void show(uint32_t){assert(!ui.parked && screen.on);++shows;redraw=false;}
void enduranceStop(const char* reason="view");void selectView(View v){view=v;enduranceStop();}
int esp_light_sleep_start(){assert(ext && timerMs && ui.parked && !screen.on && touch.asleep && rail==Serial1.on && !pwm);
    if(rail)assert(ecoPolicy.attempt && !rxLow && !Serial1.pending && !busy && !badge_eco::phone::radio::active);
    if(failStart)return ESP_FAIL;
    ++naps;ticks+=hit || stray?std::min(300u,timerMs):timerMs;
    cause=hit?ESP_SLEEP_WAKEUP_EXT0:stray?0:ESP_SLEEP_WAKEUP_TIMER;return ESP_OK;}
#define badge badge_eco
#define ridebook ridebook_eco
#include "../firmware/atlas_pro/src/radio_power_device.inc"
#include "../firmware/atlas_pro/src/endurance_device.inc"
#undef ridebook
#undef badge
}
int main(){
    // USB, or a receiver that is restoring its rate table, keeps normal navigation and input working.
    h752::src=h752::Supply::Usb;assert(!enduranceCycle(ticks) && !ecoActive && rail && !touch.asleep);
    h752::src=h752::Supply::Battery;busy=true;assert(!enduranceCycle(ticks));busy=false;
    battery.soc=-1;assert(!enduranceCycle(ticks));
    battery.soc=101;assert(!enduranceCycle(ticks));
    battery.soc=15; // automatic transition keeps the normal Endurance receiver schedule
    ecoPolicy.observe(ticks,10,4,0,false);lastPower=ticks;
    assert(enduranceCycle(ticks) && ecoActive && naps==1 && !rail && onCalls==0 && flushed==1 && finishes==1 && trip.inGap && card.gaps==1);
    assert(!ext && !timerMs && !screen.on && !pwm && shows==1);
    assert(modes[12]==OUTPUT && levels[12]==HIGH && modes[21]==INPUT);
    assert(modes[13]==OUTPUT && modes[14]==OUTPUT && !levels[13] && !levels[14]);
    badge_eco::phone::radio::active=true;
    lastPower=ticks;enduranceCycle(ticks);assert(naps==1);
    badge_eco::phone::radio::active=false;
    battery.soc=6;
    redraw=true; // a refreshed rail graph on a power check
    lastPower=ticks;assert(enduranceCycle(ticks) && shows==1 && naps==2 && onCalls==0);
    assert(ecoSession.rebuild && !redraw && ecoParked);
    hit=true;lastPower=ticks;assert(enduranceCycle(ticks));
    assert(view==View::Terrain && !ecoActive && rail && Serial1.on && ui.touch && !touch.asleep && !ui.parked && pwm==50 && !ext && !timerMs && boot.count==1);
    assert(modes[13]==INPUT && modes[14]==INPUT);
    assert(logRows.front().flags==1 && logRows.back().flags==5 && logRows.back().station==3 && logRows.back().x>0);
    const auto totals=logRows[logRows.size()-2];
    assert(totals.kind==21 && totals.ms==logRows.back().ms && totals.x==2 && totals.y==14 && totals.chain==7 && totals.prior==7);
    assert(totals.station==shows && totals.tod==0);
    ecoSession.quiet=true;h752::src=h752::Supply::Usb;ecoSession.sample();
    assert(!ecoSession.quiet && ecoSession.quietSamples==2);h752::src=h752::Supply::Battery;
    // A previous button wake is stale after a setup error or a rejected sleep.
    view=View::Endurance;hit=false;reject=true;lastPower=ticks;ecoPolicy.observe(ticks,10,4,0,false);
    enduranceCycle(ticks);assert(view==View::Endurance && ecoActive && !rail && !Serial1.on && !ext && !timerMs && ui.parked);
    assert(ecoSession.failures==1 && ecoSession.lastWake==-1);
    reject=false;failStart=true;ticks+=500;enduranceCycle(ticks);assert(ecoSession.failures==1); // backoff
    ticks+=500;enduranceCycle(ticks);assert(ecoSession.failures==2 && !ext && !timerMs && !rail);
    failStart=false;stray=true;ticks+=2000;enduranceCycle(ticks);
    assert(ecoSession.otherWakes==1 && ecoActive && !rail && ecoSession.lastWake==0);
    stray=false;ticks+=4000;lastPower=ticks;enduranceCycle(ticks);
    assert(ecoActive && !rail && ecoNaps==2 && !ecoSession.streak && ecoSession.lastWake==ESP_SLEEP_WAKEUP_TIMER);
    down=true;enduranceCycle(ticks);down=false;
    assert(view==View::Terrain && rail && !ecoActive && ecoSession.elapsed>0);
    assert(logRows.back().predicted==2 && logRows.back().delay==1);
    enduranceReport();
    // A cold start owns an awake receiver window. Several real epochs close it. USB resumes ordinary sampling.
    ecoPolicy={};view=View::Endurance;reject=false;trip.inGap=false;unsigned before=naps;lastPower=ticks;
    enduranceCycle(ticks);assert(ecoActive && ecoPolicy.attempt && rail && naps==before);
    for(int i=0;i<8;i++){ticks+=1000;lastPower=ticks;ecoPolicy.observe(ticks,12,4,20,false);enduranceCycle(ticks);}
    assert(!ecoPolicy.attempt && naps>before && !rail && logRows.back().flags==3);
    h752::src=h752::Supply::Usb;assert(!enduranceCycle(ticks) && !ecoActive && rail && Serial1.on && screen.on && !ui.parked && !touch.asleep);
    assert(ecoSession.elapsed && ecoSession.radio>0 && !ecoSession.failures);
    // With the receiver powered, wait for a clean burst and a parked panel.
    // A queued byte, RX low, a diagnostic or the phone owns the entire interval.
    h752::src=h752::Supply::Battery;ecoPolicy={};view=View::Endurance;lastPower=ticks;
    baud=115200;rxLink.verified=true;rxProbe.family=::badge::ReceiverProbe::Casic;
    before=naps;auto start=ticks;
    for(unsigned i=1;i<=4;i++){
        ticks=start+i*1000;
        rxWindow.received(ticks,{i,i,0,i,i,i*1000});enduranceCycle(ticks);
    }
    assert(naps==before && ecoParked && rail && ecoPolicy.attempt);
    ticks+=150;Serial1.pending=true;enduranceCycle(ticks);
    Serial1.pending=false;rxLow=true;enduranceCycle(ticks);
    rxLow=false;busy=true;enduranceCycle(ticks);busy=false;
    badge_eco::phone::radio::active=true;enduranceCycle(ticks);badge_eco::phone::radio::active=false;
    assert(naps==before);
    enduranceCycle(ticks);
    assert(naps==before+1 && rxWindow.naps==1 && rxWindow.slept==600 && ecoSlept==600);
    assert(rail && Serial1.on && ticks==start+4750 && !timerMs && !ext);
    assert(ecoSession.poweredSleep==600 && !ecoSession.quietSamples);
    rxWindow.received(start+5000,{5,5,0,5,5,5000});ticks=start+5140;
    hit=true;enduranceCycle(ticks);assert(view==View::Terrain && !ecoActive && rail && Serial1.on);
    // A verified, previously fixed CASIC receiver gets one hot restart
    // after a planned Endurance gap. Check the real power-switch binding.
    hit=false;ecoActive=true;view=View::Endurance;ecoPolicy={};ecoSession={};
    nmea={true,6,ticks};rxLink.verified=true;rxProbe.family=::badge::ReceiverProbe::Casic;
    assert(ecoReceiver(false));ticks+=60000;assert(ecoReceiver(true) && receiverAid.hotPending);
    lastPower=ticks;ecoCheck=ticks+700;ecoPolicy.begin(ticks);redraw=false;rxWindow={};
    ticks+=145;enduranceCycle(ticks);assert(Serial1.restarts==0);
    ticks+=10;enduranceCycle(ticks);ticks+=100;enduranceCycle(ticks);
    assert(Serial1.restarts==1 && ecoSession.hotStarts==1 && receiverAid.hotSent);
    ecoEvent(ticks,3);auto result=logRows[logRows.size()-2];
    assert(result.kind==21 && result.quality==1 && result.candidates==1 && result.listed==254);
    for(unsigned m=0;m<5;++m){
        ecoActive=true;rxLink.verified=m!=1;rxProbe.family=m==2?::badge::ReceiverProbe::Ublox : ::badge::ReceiverProbe::Casic;
        nmea={m!=0,6,ticks};assert(ecoReceiver(false));
        ticks+=m==3?400000:60000;ecoActive=m!=4;assert(ecoReceiver(true));
        assert(!receiverAid.hotPending);
    }
    // The awake supply comparison uses the same UART and shared pin transitions.
    using B=badge::Bench;
    auto step=[](unsigned elapsed,bool usb=false){
        auto old=bench.phase;ticks+=elapsed;bench.update(ticks,!usb,usb,true);benchTransition(old);
    };
    for(int cancel=0;cancel<3;++cancel){
        trip.inGap=false;unsigned prev=finishes;
        bench.arm(ticks);step(1);assert(bench.phase==B::On1 && Serial1.on && rail && !pinsReleased);
        step(90000);assert(bench.phase==B::Off && !Serial1.on && !rail && pinsReleased);
        assert(finishes==prev+1 && trip.inGap);
        if(cancel==2)stopBench();
        else step(90000,cancel==1);
        assert(bench.phase==(cancel?B::Idle:B::On2) && Serial1.on && rail && !pinsReleased);
        step(90000);assert(bench.phase==B::Idle);
    }
    for(unsigned i=0;i<4;i++){
        sdTerrain.idle=i!=0;rideMedia.synced=i!=1;rideMedia.pending=i==2;rideMedia.errors=i==3;
        bench.arm(ticks);step(1);step(90000);
        assert(!rail && pinsReleased && modes[12]==INPUT_PULLUP && modes[13]==INPUT && modes[14]==INPUT);
        stopBench();assert(rail && !pinsReleased);
    }
    failOff=true;bench.arm(ticks);step(1);step(90000);
    assert(bench.phase==B::Idle && Serial1.on && rail && !pinsReleased);
    puts("Binding: snapshots, CASIC hot wake, powered receiver nap, SD flush, BOOT, USB, bench and recovery passed.");
}
