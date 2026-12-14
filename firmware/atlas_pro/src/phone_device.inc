// SPDX-License-Identifier: GPL-3.0-only
// Only the application task may start the controller or add an observation.
namespace assist {
using namespace badge::phone;
static Planner planner;
static uint32_t lastCheck=0,replyAt=0;
static bool advertised=false,automatic=false;
void state(Screen next,unsigned digits=0){
    auto before=panel.edition;panel.change(next,digits);
    if(view==View::Phone && before!=panel.edition)redraw=true;
}
void restore(){
    unsigned pref=badge::preference("phone",0);
    panel.linked=pref==1 || pref==2;panel.enabled=pref==1;
    state(panel.linked?Ready:Idle);
}
bool save(unsigned pref){
    if(!badge::savePreference("phone",uint8_t(pref))){state(Error);return false;}
    restore();return true;
}
void launch(Kind kind){
    if(testOwns || tripped || lowPower || replay.active() || bench.phase!=badge::Bench::Idle ||
       !radio::start(kind,false,kind==Locate && view==View::Phone)){
        if(kind==Locate)planner.result(false,millis());
        state(Error);return;
    }
    automatic=view!=View::Phone;advertised=false;replyAt=0;state(Search);
}
void open(){
    radio::stop();restore();
}
void button(badge::Target target){
    using badge::Tap;
    if(target.i!=panel.edition)return; // A tap on an older frame cannot accept new digits.
    if(target.tap==Tap::PhoneFix){
        if(panel.linked && panel.enabled && panel.controls()){planner.start(millis());launch(Locate);}
        return;
    }
    if(target.tap==Tap::PhoneAuto){
        if(panel.linked && panel.controls()){save(panel.enabled?2:1);redraw=true;}
        return;
    }
    bool right=target.tap==Tap::PhoneRight;
    if(panel.state==Compare){
        if(right){radio::confirm(true);state(Bonding);return;}
        radio::confirm(false);radio::stop();state(Idle);return;
    }
    if(panel.state==Forget){
        if(!right){restore();return;}
        if(!radio::start(Sync,true)){state(Error);return;}
        if(save(0))state(Forgotten);
        return;
    }
    if(radio::active){if(!right)open();return;}
    if(right)launch(panel.linked?Sync:Pair);
    else if(panel.linked)state(Forget);
    else selectView(View::Settings);
}
void receive(const Reply& r,uint32_t now){
    if(!r.complete || replay.active() || now-r.at>8000)return;
    const bool localFresh=hasFix && now-lastFix<15000;
    auto utc=r.utcMs+uint32_t(now-r.at);
    if(!gpsClock.known || !localFresh){
        if(!gpsClock.known || std::llabs(utc-badge::clockUs()/1000)>3000){
            if(!badge::setClockUs(utc*1000)){state(Error);return;}
            gpsClock.known=rtc::pending=true;
        }
        for(unsigned i=0;i<zones.count();++i)if(zoneKey(zones.name(i))==r.zone){
            if(zones.offset(i,utc/1000)!=badge::WorldZones::Unknown){zone={};zone.fix(i,utc/1000);}
            break;
        }
        rtc::update(now);
    }
    bool useful=sdOnly && r.usable(now,hasFix,lastFix);
    Serial.printf("PHONE reply radius=%.2f age_ms=%u accepted=%d reason=%u detail=%u\n",
                  r.radius,r.age+now-r.at,useful,unsigned(r.reason),unsigned(r.detail));
    if(radio::request.kind==Locate){
        if(!r.radius)state(outcome(r.reason),r.detail);
        else state(useful?Located:r.usable(now,false,0)?Local:Stale);
    }
    if(radio::request.kind!=Pair && rideMedia.room(useful?2:1)){
        auto row=flightBase(now,19);
        r.delivery(row,radio::request,useful);
        flightAdd(row);
    }
    if(!useful)return;
    int64_t stamp=r.utcMs-r.age;
    badge::NavFix f;
    f.lat=r.lat*1e-7;f.lon=r.lon*1e-7;f.hasPrecision=true;
    f.sigma=ridebook::PositionNoise::android(r.radius);
    f.utc=stamp%86400000;f.unixSeconds=stamp/1000;
    f.hasSpeed=r.speed!=65535;f.hasCourse=r.bearing!=255;
    if(f.hasSpeed)f.speed=r.speed*.01f;
    if(f.hasCourse)f.course=r.bearing*2;
    observeFix(f,r.at-r.age,true);
    rideEpochs.finish(recordRide);redraw=true;
}
void tick(uint32_t now){
    if(radio::active){
        if(lowPower || tripped || testOwns || replay.active() || (automatic?!badge::mapView(view):view!=View::Phone)){
            radio::stop();state(Error);return;
        }
        if(radio::authReport.load()>=0){
            int event=radio::authReport.exchange(-1);
            Serial.printf("PHONE authentication status=%d\n",event);
        }
        if(!advertised && radio::advertising){advertised=true;Serial.println("PHONE advertising");}
        auto code=radio::number.load();
        if(code>=0)state(Compare,unsigned(code));
        if(radio::bonded && !panel.linked && esp_ble_get_bond_device_num()==1){
            if(!save(1)){radio::stop();return;}
            state(Bonding);
        }
        bool complete=radio::done;
        if(complete && !replyAt)replyAt=now;
        uint32_t readAt=radio::requestedAt;
        if(readAt && radio::request.manual && !complete)state(SearchingGPS);
        uint32_t budget=radio::request.timeout(now,radio::started,readAt,radio::connected);
        bool expired=now-radio::started>=budget;
        if(!expired && !radio::failed && !radio::gone && (!complete || now-replyAt<800))return;
        auto kind=radio::request.kind;
        bool ok=complete && !radio::failed && panel.linked;
        radio::stop();
        if(kind==Locate)planner.result(ok,millis());
        else if(ok)planner.misses=0;
        if(ok){state(Received);receive(radio::reply,millis());}
        else state(kind==Pair && panel.linked?Ready:expired?Timeout:Error);
        return;
    }
    if(!panel.enabled || now-lastCheck<2000 || !sdOnly || !badge::mapView(view) || splash ||
       replay.active() || lowPower || tripped || receiverBusy() || testOwns || bench.phase!=badge::Bench::Idle ||
       ui.occupied() || battery.soc<18 || !rail)return;
    lastCheck=now;
    // In Endurance share an existing retry window. Leave its nap deadlines intact.
    bool retry=ecoActive && ecoPolicy.attempt && ecoPolicy.misses && !ecoPolicy.got;
    if(ecoActive && !retry)return;
    uint32_t loss=hasFix?now-lastFix:now;
    if(!planner.due(now,loss,true,retry))return;
    auto scene=ecoScene(now);
    if(scene.model && scene.trusted && scene.tunnel.bore && !scene.open)return;
    bool useful=!scene.visible || !scene.model || !std::isfinite(scene.sigma) ||
        scene.sigma>=300 || ecoPolicy.surprising(now);
    if(planner.due(now,loss,useful,retry)){planner.start(now);launch(Locate);}
}
}
