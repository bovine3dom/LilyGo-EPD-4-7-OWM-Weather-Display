// SPDX-License-Identifier: GPL-3.0-only
// Included on the application task. The rail estimator and its observations stay in retained RAM.
namespace eco=badge::eco;
bool ecoParked=false,ecoPortOff=false,ecoRestore=false;uint32_t ecoRetry=0;uint32_t ecoCheck=0,ecoSlept=0,ecoNaps=0,ecoRadioMs=0,ecoRadioAt=0;
eco::Plan ecoLast;float ecoSpread=NAN;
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
    if(trip.started && !trip.inGap)trip.pause(now); // no measured motion, dwell or blackout while the rail is off
    return true;
}
void ecoEvent(uint32_t now,uint8_t event){
    uint32_t on=ecoRadioMs+(rail?now-ecoRadioAt:0);
    Serial.printf("ENDURANCE event=%u reason=%u naps=%u sleep_ms=%u gps_ms=%u gps_in_ms=%u ink_in_ms=%u fixes=%u\n",
        unsigned(event),unsigned(ecoLast.why),ecoNaps,ecoSlept,on,ecoLast.gps,ecoLast.ink,ecoPolicy.attemptFixes);
    if(!rideMedia.room() || replay.active())return;
    auto r=flightBase(now,12);r.flags=event;r.sigma=ecoLast.why;r.x=std::min<uint32_t>(ecoSlept,INT32_MAX);r.y=std::min<uint32_t>(on,INT32_MAX);
    r.chain=ecoLast.gps;r.prior=ecoLast.ink;r.station=ecoNaps;r.tod=ecoPolicy.attemptFixes;r.age=ecoPolicy.measured?now-ecoPolicy.fixAt:UINT32_MAX;
    r.spread=std::isfinite(ecoSpread)?uint16_t(std::clamp(lroundf(ecoSpread),0L,65534L)):65535;
    r.course=ecoPolicy.got?int16_t(std::min(32767u,(ecoPolicy.firstMs+500)/1000)):-1;
    auto src=h752::supply(battery);r.groups=src==h752::Supply::Battery?0:src==h752::Supply::Usb?1:255;
    r.speed=h752::readReg(h752::Gauge,0x10,2);r.planned=battery.mv;if(gpsClock.known)r.utc=uint32_t(time(nullptr));flightAdd(r);
}
void enduranceStop(){
    if(!ecoActive)return;
    ecoEvent(millis(),5);ecoActive=false;ecoPolicy.attempt=false;ecoInkOn();
    // Restore the UART even when the ordinary battery guard owns the receiver power switch.
    if(!lowPower && !tripped){ecoRestore=!ecoReceiver(true);ecoRetry=millis()+5000;if(ecoRestore)Serial.println("ENDURANCE retry receiver supply on live map");}
    else if(ecoPortOff){Serial1.setRxBufferSize(4096);Serial1.begin(baud,SERIAL_8N1,44,43);ecoPortOff=false;baudAt=millis();}
    touch.begin();ui.touchEnabled(true);analogWrite(11,light.duty());redraw=true;
}
eco::Scene ecoScene(uint32_t now){
    eco::Scene s;auto e=positionAt(now);auto& f=e.train.point;s.x=e.pose.p.x;s.y=e.pose.p.y;s.mpp=displayed.scale;
    s.visible=e.visible;s.station=seat.atStation() || (trip.place.id && !trip.inGap && now-trip.lastAt<=3500) || (anchor.station && now-anchor.at<60000);s.line=regions.active();auto train=trip.displayTrain();s.run=train.run;s.date=train.date;
    int measured=hasFix?measuredSpeed.kmh(now):-1;
    s.mps=e.visible && (e.speedKnown || measured>=0 || f.ok)?std::max(0.f,e.pose.v):0;
    s.speedKind=measured>=0?1:e.visible && e.speedKnown?2:0;s.kmh=measured>=0?measured:s.speedKind==2?int(lroundf(s.mps*3.6f)):-1;
    if(measured>=0)s.speedIn=eco::left(3001,now-measuredSpeed.at);
    s.model=f.ok && !e.train.pastEnd;if(s.model){
        s.call=f.next;s.platform=f.platform;s.chain=f.chain;s.dir=f.dir;s.sigma=e.train.positionSpread;s.speedSigma=e.train.speedSpread;
        s.trusted=trip.reference().run>=0 && !riderBetweenTables() && !seat.independent() && !s.station && anchor.fix.utc && anchor.sigma<=60;
        auto span=portals.at(s.line,s.chain);s.tunnel={span.lo,span.hi,span.kind==ridebook::RailPortals::Bore};
        s.open=span.kind==ridebook::RailPortals::Open && s.chain-2*s.sigma>=span.lo && s.chain+2*s.sigma<span.hi;
        s.phaseIn=eco::phaseDue(s.call,s.platform,[&](uint32_t dt){return railFusion.ahead(timetable,trip,anchor,now,dt);});
    }
    if(gpsClock.known){int64_t us=badge::clockUs();if(us>0){s.minute=us/60000000;s.minuteIn=60000-uint32_t(us/1000%60000);}}
    if(rail){auto rf=sky.sample(now);s.goodSky=rf.systems && (rf.over25>=2 || rf.signal>=4);
        s.weakSky=ridebook::reception(rf.systems,rf.listed,rf.signal,rf.over25,rf.quality)==ridebook::RFLevel::Weak;}
    return s;
}
// Button and timer are independent wake sources. Exit to the live terrain map on a button or setup error.
// This path only runs on battery. A timer wake alone keeps the panel and receiver switches as they were.
bool ecoNap(uint32_t deadline){
    bool ok=esp_sleep_pd_config(ESP_PD_DOMAIN_VDDSDIO,ESP_PD_OPTION_ON)==ESP_OK;
    bool ext=ok && esp_sleep_enable_ext0_wakeup(GPIO_NUM_0,0)==ESP_OK,timer=false;ok=ext;
    wakePressed=false;attachInterrupt(digitalPinToInterrupt(0),catchWake,FALLING);
    if(ext){rtc_gpio_pullup_en(GPIO_NUM_0);rtc_gpio_pulldown_dis(GPIO_NUM_0);}
    uint32_t before=millis();int32_t left=int32_t(deadline-before);
    bool pressed=wakePressed || digitalRead(0)==LOW;
    if(ok && left>=250 && !pressed){
        timer=esp_sleep_enable_timer_wakeup(uint64_t(left)*1000)==ESP_OK;
        esp_err_t err=timer?esp_light_sleep_start():ESP_FAIL;auto cause=esp_sleep_get_wakeup_cause();
        if(err==ESP_OK){ecoSlept+=millis()-before;++ecoNaps;}
        ok=err==ESP_OK && cause==ESP_SLEEP_WAKEUP_TIMER;
    }
    detachInterrupt(digitalPinToInterrupt(0));if(timer)esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    if(ext)esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT0);
    rtc_gpio_deinit(GPIO_NUM_0);pinMode(0,INPUT_PULLUP);bool down=digitalRead(0)==LOW;
    if(!ok || pressed || wakePressed || down){boot.begin(down,millis());selectView(View::Terrain);return false;}return true;
}
bool enduranceCycle(uint32_t now){
    if(ecoRestore && !testOwns && !lowPower && !tripped && bench.phase==badge::Bench::Idle && int32_t(now-ecoRetry)>=0){
        ecoRestore=!ecoReceiver(true);ecoRetry=millis()+30000;}
    bool eligible=!ecoRestore && view==View::Endurance && !splash && !replay.active() && !lowPower && !tripped && !testOwns &&
        bench.phase==badge::Bench::Idle && h752::supply(battery)==h752::Supply::Battery && !(battery.fault&0x7f) && battery.soc>=18;
    if(!eligible){enduranceStop();return false;}
    if(!ecoActive){if(receiverBusy() || ui.occupied())return false; // allow an existing receiver experiment to restore its rates
        ecoPolicy.ink={};ecoPolicy.attempt=ecoPolicy.tried=false;ecoPolicy.attemptFixes=ecoPolicy.misses=0;ecoActive=true;
        ecoSlept=ecoNaps=ecoRadioMs=0;ecoRadioAt=ecoCheck=now;ecoLast={};ecoSpread=NAN;
        ui.touchEnabled(false);touch.sleep();analogWrite(11,0);ledcDetachPin(11);pinMode(11,OUTPUT);digitalWrite(11,LOW);
        ecoEvent(now,1);redraw=true;
    }
    if(redraw || retryPage || int32_t(now-ecoCheck)>=0){
        auto s=ecoScene(now);ecoSpread=s.sigma;auto p=ecoPolicy.plan(now,s);
        if(!ui.waiting() && (redraw || retryPage || manualClear || !p.ink)){
            ecoInkOn();show(now);s.mpp=displayed.scale;if(!retryPage)ecoPolicy.ink.stamp(s);p=ecoPolicy.plan(now,s);
        }
        ecoLast=p;
        if(ecoPolicy.attempt){auto result=ecoPolicy.outcome(now,s);
            if(result!=eco::Policy::Listening){ecoPolicy.finish(now,result,s);ecoLast=p=ecoPolicy.plan(now,s);ecoEvent(now,result==eco::Policy::Useful?3:4);}}
        if(!ecoPolicy.attempt){
            if(!p.gps){bool powered=!rail;if(!ecoReceiver(true)){selectView(View::Terrain);return false;}
                ecoPolicy.begin(millis(),powered);ecoEvent(millis(),2);}
            else if(!ecoReceiver(false)){selectView(View::Terrain);return false;}
        }
        ecoLast=p;ecoCheck=now+std::max(50u,std::min(p.ink,ecoPolicy.attempt?750u:p.gps));
    }
    if(!ecoParked && !redraw && !retryPage && !ui.waiting()){
        if((manualClear || refreshDue) && ui.clearIdle())clearComplete();
        if(ui.tryNap()){screen.setIdleTimeout(0);screen.powerOff();ecoParked=true;}
    }
    now=millis();int32_t wait=int32_t(ecoCheck-now);
    if(ecoParked && !ecoPolicy.attempt && !rail && wait>=350){
        // Bound charger and cable detection latency. Service an enabled charger watchdog in good time.
        uint32_t guard=(battery.timer&0x30)?20000:60000;uint32_t budget=eco::left(guard,now-lastPower);
        if(budget>=350)ecoNap(now+std::min(uint32_t(wait),budget));
    }
    return true;
}
