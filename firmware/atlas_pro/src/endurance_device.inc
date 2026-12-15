// SPDX-License-Identifier: GPL-3.0-only
// Included on the application task. The rail estimator and its observations stay in retained RAM.
namespace eco=badge::eco;
bool ecoParked=false,ecoPortOff=false,ecoRestore=false;uint32_t ecoRetry=0;uint32_t ecoCheck=0,ecoSlept=0,ecoNaps=0,ecoRadioMs=0,ecoRadioAt=0;
eco::Plan ecoLast;float ecoSpread=NAN;
// Retain the last session for a USB query, even after the five-second sample ring wraps.
struct EcoSession {
    const char* state=nullptr;
    uint32_t start=0,elapsed=0,radio=0,retryAt=0,failures=0,otherWakes=0,streak=0;
    int lastError=0,lastWake=-1;
    uint32_t poweredSleep=0,snapshots=0,paintMs=0,quietSamples=0;
    int32_t quietSum=0,quietMin=INT32_MAX,quietMax=0;
    bool quiet=false;
    void sample(){
        if(!quiet)return;
        quiet=false;
        // The ordinary five-second power poll ran before the receiver or
        // display could restart. Exclude charger insertion and failed reads.
        if(h752::supply(battery)!=h752::Supply::Battery || battery.ma<0)return;
        int32_t drain=-int16_t(battery.ma);
        if(drain<0 || drain>=32768)return;
        ++quietSamples;quietSum+=drain;
        quietMin=std::min(quietMin,drain);quietMax=std::max(quietMax,drain);
    }
} ecoSession;
uint32_t ecoOnMs(uint32_t now){return ecoRadioMs+(rail?now-ecoRadioAt:0);}
void enduranceReport(){
    auto& e=ecoSession;if(!e.state)return;
    auto now=millis();
    Serial.printf("ECO1 state=%s start_ms=%u elapsed_ms=%u sleep_ms=%u gps_ms=%u naps=%u failures=%u other_wakes=%u error=%d wake=%d\n",
                  e.state,e.start,ecoActive?now-e.start:e.elapsed,ecoSlept,ecoActive?ecoOnMs(now):e.radio,
                  ecoNaps,e.failures,e.otherWakes,e.lastError,e.lastWake);
    Serial.printf("ECO2 powered_sleep_ms=%u snapshots=%u paint_ms=%u quiet_n=%u quiet_sum_mA=%d quiet_min_mA=%d quiet_max_mA=%d\n",
                  e.poweredSleep,e.snapshots,e.paintMs,e.quietSamples,e.quietSum,e.quietSamples?e.quietMin:-1,e.quietMax);
}
void ecoInkOn(){if(ecoParked){screen.powerOn();screen.setIdleTimeout(5);ui.resumeNap();ecoParked=false;}}
bool ecoReceiver(bool on){
    if(on){if(ecoPortOff){btst::Peripherals::deselect();Serial1.setRxBufferSize(4096);Serial1.begin(baud,SERIAL_8N1,44,43);ecoPortOff=false;baudAt=millis();}
        if(rail)return true;
        ecoRadioAt=millis();return gpsPower(true);}
    if(ecoPortOff)return !rail;
    rideEpochs.finish(recordRide); // include a pending GGA even if its RMC did not arrive
    flightCardTick(millis(),rail && !tripped && !lowPower,true);
    uint32_t now=millis();if(rail){if(!gpsPower(false))return false;ecoRadioMs+=now-ecoRadioAt;}
    Serial1.end();pinMode(43,INPUT);pinMode(44,INPUT);btst::Peripherals::releasePins();ecoPortOff=true;nmea={};batch={};fixTicks={};
    if(cardRide)cardRide->gap();
    if(trip.started && !trip.inGap)trip.pause(now); // no measured motion, dwell or blackout while the rail is off
    return true;
}
void ecoEvent(uint32_t now,uint8_t event){
    uint32_t on=ecoOnMs(now);
    Serial.printf("ENDURANCE event=%u reason=%u naps=%u sleep_ms=%u gps_ms=%u gps_in_ms=%u ink_in_ms=%u fixes=%u\n",
        unsigned(event),unsigned(ecoLast.why),ecoNaps,ecoSlept,on,ecoLast.gps,ecoLast.ink,ecoPolicy.attemptFixes);
    if(!rideMedia.room() || replay.active())return;
    // Pair totals with the following type 12 row. Use the existing flush.
    if(rideMedia.room(2)){
        auto& e=ecoSession;auto m=flightBase(now,21);
        m.flags=event;m.station=e.snapshots;m.age=e.paintMs;m.tod=e.poweredSleep;
        m.x=e.quietSamples;m.y=e.quietSum;m.chain=e.quietSamples?e.quietMin:-1;m.prior=e.quietSamples?e.quietMax:-1;
        flightAdd(m);
    }
    auto r=flightBase(now,12);r.flags=event;r.sigma=ecoLast.why;r.x=std::min<uint32_t>(ecoSlept,INT32_MAX);r.y=std::min<uint32_t>(on,INT32_MAX);
    r.predicted=std::min(32767u,ecoSession.failures);r.delay=std::min(32767u,ecoSession.otherWakes);
    r.chain=ecoLast.gps;r.prior=ecoLast.ink;r.station=ecoNaps;r.tod=ecoPolicy.attemptFixes;r.age=ecoPolicy.measured?now-ecoPolicy.fixAt:UINT32_MAX;
    r.spread=std::isfinite(ecoSpread)?uint16_t(std::clamp(lroundf(ecoSpread),0L,65534L)):65535;
    r.course=ecoPolicy.got?int16_t(std::min(32767u,(ecoPolicy.firstMs+500)/1000)):-1;
    auto src=h752::supply(battery);r.groups=src==h752::Supply::Battery?0:src==h752::Supply::Usb?1:255;
    r.speed=h752::readReg(h752::Gauge,0x10,2);r.planned=battery.mv;if(gpsClock.known)r.utc=uint32_t(time(nullptr));flightAdd(r);
}
void enduranceStop(const char* reason){
    if(!ecoActive)return;
    auto now=millis();ecoSession.state=reason;ecoSession.elapsed=now-ecoSession.start;ecoSession.radio=ecoOnMs(now);
    ecoEvent(now,5);ecoActive=false;ecoPolicy.attempt=false;ecoInkOn();
    // Restore the UART even when the ordinary battery guard owns the receiver power switch.
    if(!lowPower && !tripped){ecoRestore=!ecoReceiver(true);ecoRetry=millis()+5000;if(ecoRestore)Serial.println("ENDURANCE retry receiver supply on live map");}
    else if(ecoPortOff){Serial1.setRxBufferSize(4096);Serial1.begin(baud,SERIAL_8N1,44,43);ecoPortOff=false;baudAt=millis();}
    touch.begin();ui.touchEnabled(true);analogWrite(11,light.duty());redraw=true;
}
eco::Scene ecoScene(uint32_t now){
    eco::Scene s;auto e=positionAt(now);auto& f=e.train.point;s.x=e.pose.p.x;s.y=e.pose.p.y;s.mpp=displayed.scale;
    s.visible=e.visible();s.station=seat.atStation() || (trip.place.id && !trip.inGap && now-trip.lastAt<=3500) || (anchor.station && now-anchor.at<60000);s.line=regions.active();auto train=trip.displayTrain();s.run=train.run;s.date=train.date;
    int measured=hasFix?measuredSpeed.kmh(now):-1;
    s.mps=e.visible() && (e.speedKnown || measured>=0 || f.ok)?std::max(0.f,e.pose.v):0;
    s.speedKind=measured>=0?1:e.visible() && e.speedKnown?2:0;s.kmh=measured>=0?measured:s.speedKind==2?int(lroundf(s.mps*3.6f)):-1;
    if(measured>=0)s.speedIn=eco::left(3001,now-measuredSpeed.at);
    s.model=f.ok && !e.train.pastEnd;if(s.model){
        s.call=f.next;s.platform=f.platform;s.chain=f.chain;s.dir=f.dir;s.sigma=e.train.positionSpread;s.speedSigma=e.train.speedSpread;
        if(!cardEndurance(s,ecoPolicy,now))
            eco::route(s,now,!seat.independent(),portals,railFusion,timetable,trip,anchor);
    }
    if(gpsClock.known){int64_t us=badge::clockUs();if(us>0){s.minute=us/60000000;s.minuteIn=60000-uint32_t(us/1000%60000);}}
    if(rail){auto rf=sky.sample(now);s.goodSky=rf.systems && (rf.over25>=2 || rf.signal>=4);
        s.weakSky=ridebook::reception(rf.systems,rf.listed,rf.signal,rf.over25,rf.quality)==ridebook::RFLevel::Weak;}
    return s;
}
// EXT0 owns BOOT during a nap. A digital edge while the pin changes function
// cannot distinguish a button press from the GPIO/RTC handover.
void ecoNap(uint32_t deadline){
    auto& e=ecoSession;
    if(e.streak && int32_t(millis()-e.retryAt)<0)return;
    bool pressed=digitalRead(0)==LOW;
    esp_err_t err=esp_sleep_pd_config(ESP_PD_DOMAIN_VDDSDIO,ESP_PD_OPTION_ON);
    if(err==ESP_OK)err=esp_sleep_enable_ext0_wakeup(GPIO_NUM_0,0);
    bool ext=err==ESP_OK,timer=false;
    if(ext){rtc_gpio_pullup_en(GPIO_NUM_0);rtc_gpio_pulldown_dis(GPIO_NUM_0);}
    uint32_t before=millis();int32_t left=int32_t(deadline-before);
    int cause=-1;
    // The timer is the primary wake source. UART wake would consume
    // the first bytes of a sentence. Check the line again at entry.
    if(ext && left>=250 && !pressed && (!rail || (!Serial1.available() && digitalRead(44)==HIGH))){
        err=esp_sleep_enable_timer_wakeup(uint64_t(left)*1000);timer=err==ESP_OK;
        if(timer)err=esp_light_sleep_start();
        if(err==ESP_OK){
            cause=esp_sleep_get_wakeup_cause();e.lastWake=cause;
            uint32_t elapsed=millis()-before;
            ecoSlept+=elapsed;++ecoNaps;
            if(rail){e.poweredSleep+=elapsed;rxWindow.woke(elapsed,elapsed>uint32_t(left)?elapsed-left:0);}
            else e.quiet=cause==ESP_SLEEP_WAKEUP_TIMER && elapsed>=10000;
            if(!(ecoNaps%8))rtc::wake();
        }
    }
    if(timer)esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    if(ext)esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT0);
    rtc_gpio_deinit(GPIO_NUM_0);pinMode(0,INPUT_PULLUP);bool down=digitalRead(0)==LOW;
    if(pressed || down || cause==ESP_SLEEP_WAKEUP_EXT0){
        boot.begin(down,millis());enduranceStop("boot");selectView(View::Terrain);return;
    }
    if(err==ESP_OK && (!timer || cause==ESP_SLEEP_WAKEUP_TIMER)){e.streak=0;return;}
    // A rejected nap still leaves a valid map and receiver schedule. Keep the
    // normal loop polling BOOT and the charger until the next bounded retry.
    if(err!=ESP_OK){++e.failures;e.lastError=err;}else ++e.otherWakes;
    e.retryAt=millis()+(1000u<<std::min(e.streak,4u));++e.streak;
}
bool enduranceCycle(uint32_t now){
    if(ecoActive)ecoSession.sample();
    if(ecoRestore && !testOwns && !lowPower && !tripped && bench.phase==badge::Bench::Idle && int32_t(now-ecoRetry)>=0){
        ecoRestore=!ecoReceiver(true);ecoRetry=millis()+30000;}
    bool eligible=!ecoRestore && view==View::Endurance && !splash && !replay.active() && !lowPower && !tripped && !testOwns &&
        bench.phase==badge::Bench::Idle && h752::supply(battery)==h752::Supply::Battery && !(battery.fault&0x7f) && battery.soc>=18;
    if(!eligible){enduranceStop(h752::supply(battery)==h752::Supply::Usb?"usb":"guard");return false;}
    if(!ecoActive){if(receiverBusy() || ui.occupied())return false; // allow an existing receiver experiment to restore its rates
        ecoPolicy.ink={};ecoPolicy.attempt=ecoPolicy.tried=false;ecoPolicy.attemptFixes=ecoPolicy.misses=0;ecoActive=true;
        ecoSession={};ecoSession.state="active";ecoSession.start=now;
        ecoSlept=ecoNaps=ecoRadioMs=0;ecoRadioAt=ecoCheck=now;ecoLast={};ecoSpread=NAN;
        ui.touchEnabled(false);touch.sleep();analogWrite(11,0);ledcDetachPin(11);pinMode(11,OUTPUT);digitalWrite(11,LOW);
        ecoEvent(now,1);redraw=true;
    }
    if(redraw || retryPage || int32_t(now-ecoCheck)>=0){
        auto s=ecoScene(now);ecoSpread=s.sigma;auto p=ecoPolicy.plan(now,s);
        if(!ui.waiting() && (redraw || retryPage || manualClear || !p.ink)){
            uint32_t start=millis();ecoInkOn();show(now);ecoSession.paintMs+=millis()-start;
            s.mpp=displayed.scale;if(!retryPage){ecoPolicy.ink.stamp(s);++ecoSession.snapshots;}
            p=ecoPolicy.plan(now,s);
        }
        ecoLast=p;
        if(ecoPolicy.attempt){auto result=ecoPolicy.outcome(now,s);
            if(result!=eco::Policy::Listening){ecoPolicy.finish(now,result,s);ecoLast=p=ecoPolicy.plan(now,s);ecoEvent(now,result==eco::Policy::Useful?3:4);}}
        if(!ecoPolicy.attempt){
            if(!p.gps){bool powered=!rail;if(!ecoReceiver(true)){enduranceStop("gps_on");selectView(View::Terrain);return false;}
                ecoPolicy.begin(millis(),powered);ecoEvent(millis(),2);}
            else if(!ecoReceiver(false)){enduranceStop("gps_off");selectView(View::Terrain);return false;}
        }
        ecoLast=p;ecoCheck=now+std::max(50u,std::min(p.ink,ecoPolicy.attempt?750u:p.gps));
    }
    if(!ecoParked && !redraw && !retryPage && !ui.waiting()){
        if((manualClear || refreshDue) && ui.clearIdle())clearComplete();
        if(ui.tryNap()){screen.setIdleTimeout(0);screen.powerOff();ecoParked=true;}
    }
    now=millis();int32_t wait=int32_t(ecoCheck-now);
    if(ecoParked && !badge::phone::radio::active && wait>=250){
        // Bound charger and cable detection latency. Service an enabled charger watchdog in good time.
        uint32_t guard=(battery.timer&0x30)?20000:60000;
        uint32_t budget=std::min(uint32_t(wait),eco::left(guard,now-lastPower));
        if(!rail && !ecoPolicy.attempt && budget>=350)ecoNap(now+budget);
        if(rail && ecoPolicy.attempt && baud==badge::ReceiverLink::Fast && rxLink.verified &&
           rxProbe.family==badge::ReceiverProbe::Casic && !receiverBusy() && !receiverAid.sending() && !Serial1.available()){
            auto span=std::min(budget,rxWindow.room(now));
            if(span>=250)ecoNap(now+span);
        }
    }
    return true;
}
