// SPDX-License-Identifier: GPL-3.0-only
// H752-01. The touch task and panel share the I2C driver lock.
namespace rtc {
constexpr uint8_t Address=0x51;
bool configured=false;
int savedZone=-1;
uint32_t checked=0;
bool pending=false;
bool read(badge::PcfClock& clock){
    size_t n=0;uint8_t start=0;
    return i2cWriteReadNonStop(0,Address,&start,1,clock.reg,9,40,&n)==ESP_OK && n==9;
}
void report(){
    badge::PcfClock p;
    bool ok=read(p);
    Serial.printf("CLOCK check system=%lld rtc=%lld valid=%d heap=%u largest=%u\n",
                  (long long)time(nullptr),(long long)p.utc(),ok && bool(p.utc()),ESP.getFreeHeap(),ESP.getMaxAllocHeap());
}
void restore(){
    Preferences prefs;badge::PcfClock p;
    if(prefs.begin("atlas_prefs",true)){
        configured=prefs.getBool("pcf_utc",false);
        zone.id=savedZone=zones.find(prefs.getString("tz","").c_str());prefs.end();
    }
    bool present=read(p);
    auto t=time(nullptr);
    if(present && configured && p.utc() && (!badge::PcfClock::valid(t) || std::llabs(p.utc()-t)>2))
        badge::setClockUs(p.utc()*1000000);
    gpsClock.known=badge::PcfClock::valid(time(nullptr));
    pending=gpsClock.known;
    Serial.printf("CLOCK rtc=%d initialized=%d valid=%d system=%d zone=%s\n",present,configured,
        bool(p.utc()),gpsClock.known,savedZone<0?"UTC":zones.name(savedZone));
}
void update(uint32_t now){
    if(replay.active() || !gpsClock.known)return;
    if(savedZone!=zone.id && zone.id>=0){
        Preferences prefs;
        if(prefs.begin("atlas_prefs",false)){
            if(prefs.putString("tz",zones.name(zone.id)))savedZone=zone.id;
            prefs.end();
        }
    }
    if(!pending && checked && now-checked<3600000)return;
    checked=now;pending=false;
    badge::PcfClock p;
    if(!read(p))return;
    auto t=time(nullptr);
    if((configured && std::llabs(p.utc()-t)<=2) || !p.encode(t))return;
    uint8_t burst[8]={2};memcpy(burst+1,p.reg+2,7);
    if((p.reg[0]&0xa8) && !h752::writeReg(Address,0,0))return;
    if(i2cWrite(0,Address,burst,sizeof burst,40)!=ESP_OK || !read(p) || std::llabs(p.utc()-t)>1){
        Serial.println("CLOCK RTC verification failed");return;
    }
    if(!configured){
        Preferences prefs;if(prefs.begin("atlas_prefs",false)){
            configured=prefs.putBool("pcf_utc",true);prefs.end();
        }
    }
    Serial.printf("CLOCK RTC verified initialized=%d\n",configured);
}
// The crystal also measures long sleeps. Correct RC drift only after a valid prior sync.
void wake(){
    badge::PcfClock p;
    if(!replay.active() && configured && gpsClock.known && read(p) && p.utc() &&
       std::llabs(p.utc()-time(nullptr))>2)badge::setClockUs(p.utc()*1000000);
}
}
