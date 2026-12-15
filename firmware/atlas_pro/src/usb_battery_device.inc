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
    if(window.mode && (window.expired(now) || bench.phase==badge::Bench::Idle || view!=View::Menu))cancel();
}
void check(const h752::Sample& s,uint32_t now){
    if(!window.mode){if(window.ticket)restore();return;}
    if(!window.isolated(s,tripped) || (now-window.started>=5000 && !window.measuring(s,tripped))){
        Serial.println("USBBAT stopped by gauge check");cancel();
    }
}
unsigned variant=0;
int expectedRail=0;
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
    if(window.mode!=Window::Sleep)return;
    // Sample before the receiver, panel or charger starts again. Retain the
    // result for a later USB query if the host misses the wake message.
    auto sample=h752::sample();
    auto elapsed=uint32_t(millis()-window.started);
    bool ok=timer && pins>=0 && (pins&1)==expectedRail && !window.expired(millis()) && window.measuring(sample,tripped);
    reading={true,ok,elapsed,int16_t(sample.ma),sample.mv,pins,sample.input,variant};
    h752::policy(sample,tripped);
    restore();reading.report();
}
void start(unsigned mode,unsigned step=0){
    if(!ready || !trace || window.ticket || testOwns || tripped || lowPower || ecoActive || replay.active() ||
       !rail || receiverBusy() || badge::phone::radio::active || ui.occupied() || sdSleep.armed ||
       bench.phase!=badge::Bench::Idle || (view!=View::Menu && !(mode==Window::Sleep && view==View::Rail))){
        Serial.println("USBBAT busy");return;
    }
    auto sample=h752::sample();
    h752::policy(sample,tripped);
    if(!window.begin(mode,sample,tripped,millis(),save)){
        restore();Serial.println("USBBAT input guard");return;
    }
    Serial.printf("USBBAT start mode=%u ms=%u\n",mode,window.started);
    if(mode==Window::Sleep){
        reading={};variant=step;expectedRail=0;
        sleepNow(true,false,false,step?12:15);
        variant=0;
        restore(); // BOOT setup or timer failure before the wake handler
    }else{
        bench.arm(millis());
        lastPower=millis(); // Allow one full gauge interval after the switch.
    }
}
}
