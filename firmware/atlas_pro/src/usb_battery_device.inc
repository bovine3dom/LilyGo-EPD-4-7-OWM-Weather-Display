// SPDX-License-Identifier: GPL-3.0-only
// Profile builds only. This fixture owns the charger input, never BATFET.
namespace usbTest {
using Window=badge::UsbBattery;
constexpr auto key="usb_input";
bool save(uint8_t value){
    return badge::savePreference(key,value) && badge::preference(key,0xff)==value;
}
void restore(){
    if(!window.ticket)return;
    bool ok=window.restore(save,[]{delay(450);});
    lastPower=millis()-5000;
    Serial.printf("USBBAT restore=%d input=%d\n",ok,h752::readReg(h752::Charger,0));
}
void recover(){
    auto cookie=badge::preference(key,0);
    if(Window::pending(cookie)){window.ticket=cookie;restore();}
}
void cancel(){
    if(!window.mode)return;
    stopBench();restore();
}
void tick(uint32_t now){
    if(!window.mode)return;
    bool left=window.mode==Window::Series?view!=View::Rail:bench.phase==badge::Bench::Idle || view!=View::Menu;
    if(window.expired(now) || left)cancel();
}
void check(const h752::Sample& s,uint32_t now){
    if(!window.mode){if(window.ticket)restore();return;}
    auto settle=window.mode==Window::Series?Window::Settle:5000u;
    if(!window.isolated(s,tripped) || (now-window.started>=settle && !window.measuring(s,tripped))){
        Serial.println("USBBAT stopped by gauge check");cancel();
    }
}
unsigned variant=0;
int expectedRail=0;
uint32_t sleepStart=0;bool sleeping=false;
struct SleepReading {
    bool taken=false,valid=false;
    uint32_t elapsed=0;
    int ma=0,mv=0,pins=0,input=0;
    unsigned step=0;
    void report()const{
        if(taken)Serial.printf("USBBAT sleep valid=%u ms=%u mA=%d mV=%d pins=%x input=%d step=%u\n",
                               unsigned(valid),elapsed,ma,mv,unsigned(pins),input,step);
    }
} reading;
void wake(bool timer,int pins){
    if(!sleeping)return;
    // Sample before the receiver, panel or charger starts again. Retain the
    // result for a later USB query if the host misses the wake message.
    auto sample=h752::sample();
    auto elapsed=uint32_t(millis()-sleepStart);
    bool ok=timer && pins>=0 && (pins&1)==expectedRail && !window.expired(millis()) && window.measuring(sample,tripped);
    reading={true,ok,elapsed,int16_t(sample.ma),sample.mv,pins,sample.input,variant};
    h752::policy(sample,tripped);
    if(!ok || window.mode!=Window::Series)restore();
    reading.report();
}
void start(unsigned mode,unsigned step=0){
    bool continuation=window.mode==Window::Series && mode==Window::Sleep;
    bool page=mode==Window::Series?view==View::Rail:view==View::Menu || (mode==Window::Sleep && view==View::Rail);
    if(!ready || !trace || (window.ticket && !continuation) || testOwns || tripped || lowPower || ecoActive || replay.active() ||
       !rail || receiverBusy() || badge::phone::radio::active || ui.occupied() || sdSleep.armed ||
       bench.phase!=badge::Bench::Idle || !page){
        Serial.println("USBBAT busy");return;
    }
    auto sample=h752::sample();
    h752::policy(sample,tripped);
    if(continuation){
        if(!window.readyForSleep(millis(),sample,tripped)){Serial.println("USBBAT settling or expired");return;}
    }else if(!window.begin(mode,sample,tripped,millis(),save)){
        restore();Serial.println("USBBAT input guard");return;
    }
    Serial.printf("USBBAT start mode=%u ms=%u\n",mode,unsigned(millis()));
    if(mode==Window::Sleep){
        reading={};variant=step;expectedRail=0;sleepStart=millis();sleeping=true;
        sleepNow(true,false,false,step?12:15);
        variant=0;sleeping=false;
        if(!reading.taken || !continuation)restore();
    }else if(mode!=Window::Series){
        bench.arm(millis());
        lastPower=millis(); // Allow one full gauge interval after the switch.
    }
}
}
