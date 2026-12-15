// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/usb_battery.h"
#include "../firmware/atlas_pro/src/power_trace.h"
#include "../firmware/atlas_pro/src/receiver_link.h"
#include <cassert>
#include <cstdio>

using Test=badge::UsbBattery;
static uint8_t mark;
static bool fault;
static bool save(uint8_t v){
    if(fault)return false;
    if(v)assert(!(Wire.charger[0]&Test::HiZ));
    mark=v;return true;
}
static void word(int r,unsigned n){Wire.gauge[r]=n;Wire.gauge[r+1]=n>>8;}
static void reset(){
    Wire={};mark=0;fault=false;
    Wire.charger[20]=0x46;Wire.charger[0]=0x43;Wire.charger[3]=0x1a;
    Wire.charger[4]=6;Wire.charger[6]=0x5a;Wire.charger[7]=0x8d;Wire.charger[11]=0x5c;Wire.charger[17]=0x98;
    word(6,3012);word(8,4134);word(10,0x5028);word(12,0);word(20,0);word(44,100);
}
// Run the actual profile binding with a simulated charger and timer wake.
namespace badge {
bool savePreference(const char*,uint8_t v){return save(v);}
uint8_t preference(const char*,uint8_t){return mark;}
namespace phone::radio {bool active=false;}
}
namespace device {
namespace usbTest {Test window;}
badge::ReceiverWindow rxWindow;
struct : TestSerial {
    uint32_t timeout=0;
    void setTxTimeoutMs(uint32_t ms){timeout=ms;}
} Serial;
enum class View {Menu,Rail,Endurance};
View view=View::Menu;
constexpr uint32_t USB_SERIAL_JTAG_PAD_PULL_OVERRIDE=1u<<8,USB_SERIAL_JTAG_DP_PULLUP=1u<<9;
uint32_t USB_SERIAL_JTAG_CONF0_REG=USB_SERIAL_JTAG_DP_PULLUP;
#define REG_READ(r) (r)
#define REG_SET_BITS(r,b,m) ((r)=((r)&~(m))|((b)&(m)))
void selectView(View next){view=next;}
badge::Bench bench;
bool ready=true,trace=true,testOwns=false,tripped=false,lowPower=false,ecoActive=false,rail=true;
struct {bool active(){return false;}bool occupied(){return false;}bool armed=false;} replay,ui,sdSleep;
uint32_t now=1000,lastPower=0;
uint32_t millis(){return now;}
void delay(unsigned n){now+=n;}
#include "../firmware/atlas_pro/src/usb_data_device.inc"
bool detached(){return (USB_SERIAL_JTAG_CONF0_REG&usbPullMask)==USB_SERIAL_JTAG_PAD_PULL_OVERRIDE;}
bool receiverBusy(){return false;}
void stopBench(){bench.phase=badge::Bench::Idle;}
void sleepNow(bool,bool,bool,unsigned);
#include "../firmware/atlas_pro/src/usb_battery_device.inc"
bool timerFail=false;
void sleepNow(bool timed,bool nap,bool rest,unsigned seconds){
    assert(timed && !nap && !rest && seconds==15 && mark && (Wire.charger[0]&Test::HiZ));
    if(timerFail)return;
    now+=seconds*1000;word(12,uint16_t(-42));usbTest::wake(true,0);
}
void run(){
    using namespace usbTest;
    for(uint32_t bits=0;bits<4;++bits){
        USB_SERIAL_JTAG_CONF0_REG=(bits<<8)|5;
        auto pull=detachUsbData();
        assert(detached() && (USB_SERIAL_JTAG_CONF0_REG&5)==5);
        USB_SERIAL_JTAG_CONF0_REG^=1;
        restoreUsbData(pull);
        assert(USB_SERIAL_JTAG_CONF0_REG==((bits<<8)|4));
    }
    USB_SERIAL_JTAG_CONF0_REG=USB_SERIAL_JTAG_DP_PULLUP;
    reset();start(Test::Menu);assert(window.mode && mark);
    word(12,uint16_t(-89));check(h752::sample(),now+=5000);
    tick(now+=14999);assert(mark);tick(++now);
    assert(!mark && !window.mode && Wire.charger[0]==0x43 && bench.phase==badge::Bench::Idle);
    start(Test::Compare);check(h752::sample(),now+=5000);assert(window.mode);
    view=View::Rail;tick(now);assert(!mark && !window.mode);
    start(Test::Compare);assert(!mark);
    start(Test::Sleep);assert(reading.valid && reading.ma==-42 && !mark && !window.mode);
    timerFail=true;start(Test::Sleep);assert(!reading.taken && !mark && !window.mode);
    view=View::Menu;start(Test::Menu);word(12,0);check(h752::sample(),now+=5000);
    assert(!mark && !window.mode);
    start(Test::Compare);assert(mark);window={};bench={};recover();assert(!mark && Wire.charger[0]==0x43);
    // Keep a full cell on discharge through a series. A sleeping gauge can
    // retain its last USB reading for twenty seconds.
    timerFail=false;view=View::Rail;word(10,0x5268);start(Test::Series);assert(mark);
    check(h752::sample(),now+=15000);tick(now);assert(mark);
    start(Test::Sleep);assert(mark && !reading.taken);
    word(10,0x4269);word(12,uint16_t(-88));now+=11000;
    start(Test::Sleep);assert(reading.valid && reading.elapsed==15000 && mark);
    start(Test::Sleep);assert(reading.valid && mark);
    now=window.started+Test::Limit-10000;
    assert(!window.readyForSleep(now,h752::sample(),false));
    tick(now+10000);assert(!mark && !(Wire.charger[3]&16) && Wire.charger[0]==0x43);
    // The full-charge alarm blocks a fresh charge. Only the ordinary
    // charger policy can enable it once the gauge clears the alarm.
    h752::policy(h752::sample(),tripped);assert(!(Wire.charger[3]&16));
    word(10,0x4028);Wire.charger[11]=0x44;
    h752::policy(h752::sample(),tripped);assert(Wire.charger[3]&16);
    start(Test::Sleep,0,1);assert(!mark && !detached());
    for(unsigned i=0;i<4;i++){
        start(Test::Series);assert(mark);
        start(Test::Sleep,0,2);assert(!detached());
        now+=Test::Settle;
        start(Test::Sleep,0,3);assert(!detached());
        if(i==3){
            now+=Test::Limit-100000;start(Test::Sleep,0,1);assert(!detached());cancel();
        }else{
            unsigned mode=1+i%2;start(Test::Sleep,0,mode);
            assert(detached() && view==View::Endurance && ecoRun.mode==mode && mark);
            assert(Serial.timeout==(mode==1?100u:0u));rxWindow.epochs+=88;
            ecoRun.poll(6);ecoRun.poll(8);now=ecoRun.start+EcoRun::Duration-1;tick(now);assert(detached());
            if(!i)tick(++now);
            if(i==1){view=View::Menu;tick(now);}
            if(i==2){word(12,0);check(h752::sample(),now);}
            assert(!Serial.timeout && ecoRun.after.epochs-ecoRun.before.epochs==88);
            assert(!ecoRun.mode && ecoRun.previous==mode && ecoRun.total==14 && ecoRun.worst==8);
            assert(view==(i==1?View::Menu:View::Rail));view=View::Rail;
        }
        assert(!mark && USB_SERIAL_JTAG_CONF0_REG==USB_SERIAL_JTAG_DP_PULLUP && Wire.charger[0]==0x43);
    }
}
}
int main(){
    device::run();
    reset();Test t;auto original=Wire.charger;
    auto s=h752::sample();
    auto reject=[&](h752::Sample bad){
        assert(!t.begin(1,bad,false,0,save) && !t.ticket && !mark && Wire.charger==original);
    };
    for(int i=0;i<18;++i){
        auto b=s;
        switch(i){
            case 0:b.id=0xff;break;case 1:b.ctrl|=32;break;case 2:b.batfet|=32;break;
            case 3:b.timer=0;break;case 4:b.temp=2770;break;case 5:b.soc=29;break;
            case 6:b.fault=1;break;case 7:b.latched=0x40;break;case 8:b.vbus=0;break;
            case 9:b.status=0;break;case 10:b.input|=128;break;case 11:b.battery=0;break;
            case 12:b.rate=7;break;case 13:b.target=0x60;break;case 14:b.input=9;break;
            case 15:b.mv=3499;break;case 16:b.ma=-1;break;case 17:b.timer|=0x10;break;
        }
        reject(b);
    }
    auto full=s;full.battery|=Test::ChargeAlarm;reject(full);
    assert(!t.begin(Test::Series,full,false,0,save));
    full.battery|=Test::Full;
    for(int mask:{0x8000,0x800,0x400,0x100,4,2}){
        auto bad=full;bad.battery|=mask;assert(!t.begin(Test::Series,bad,false,0,save));
    }
    fault=true;reject(s);fault=false;
    assert(!t.begin(1,s,true,0,save) && !t.begin(5,s,false,0,save));
    assert(t.begin(Test::Sleep,s,false,UINT32_MAX-10,save) && mark==Test::Cookie+3);
    assert(!t.expired(19988) && t.expired(19989));
    assert(!t.begin(Test::Compare,s,false,1,save));
    auto isolated=original;isolated[0]|=0x80;
    assert(Wire.charger==isolated && !t.measuring(h752::sample(),false));
    word(12,uint16_t(-42));s=h752::sample();
    assert(t.measuring(s,false) && !t.measuring(s,true));
    // Whether the IC reports VBUS or hides it, BATFET cut stays blocked.
    assert(h752::supply(s)==h752::Supply::Usb && !h752::switchOffBattery());
    Wire.charger[11]=Wire.charger[17]=0;
    assert(t.measuring(h752::sample(),false) && h752::supply(h752::sample())==h752::Supply::Unknown);
    assert(!h752::switchOffBattery() && Wire.charger[9]==0);
    // Reset in the middle: restore before starting another test. Simulate
    // automatic input detection raising the current limit during restart.
    Test reboot;reboot.ticket=mark;
    failWrite=true;assert(!reboot.restore(save,[]{assert(false);}) && mark);failWrite=false;
    assert(reboot.restore(save,[]{assert(Wire.charger[0]==0x43);Wire.charger[0]=0x7f;}));
    assert(!mark && Wire.charger[0]==0x43);
    reset();t={};assert(t.begin(Test::Compare,h752::sample(),false,0,save));
    assert(!t.expired(299999) && t.expired(300000));
    Wire.charger[0]=0xc1;fault=true;
    assert(!t.restore(save,[]{}));assert(mark && !t.mode && Wire.charger[0]==0x41);
    fault=false;assert(t.restore(save,[]{assert(false);}) && !mark && Wire.charger[0]==0x41);
    // Even an ambiguous failed write leaves a recovery ticket.
    reset();failWrite=true;
    assert(!t.begin(Test::Menu,h752::sample(),false,0,save) && mark);failWrite=false;
    assert(t.restore(save,[]{assert(false);}) && !mark && Wire.charger==original);
    puts("USB battery: input isolation, fault guards, reset recovery, current caps and timeout passed.");
}
