// SPDX-License-Identifier: GPL-3.0-only
// Run on the application task between SD operations. Close a COPY of the
// meter. A failed save, a cable change or a missed cut leaves the ride open.
bool saveBeforeOff(bool emergency){
    rideEpochs.finish(recordRide);
    uint32_t now=millis();auto copy=trip.meter;
    bool safe=rail && !tripped && !testOwns && bench.phase==badge::Bench::Idle;
    if(!emergency || !rideMedia.recording()){
        flushJourney();
        if(!archiveWithoutFix(now) || (trip.started && !copy.new_trip(now,archiveRide)))return false;
        flightCardTick(now,safe,true);return !rideMedia.pending;
    }
    badge::RideCheckpoint checkpoint;
    bool history=!trip.started || copy.new_trip(now,[&](const ridebook::RideMeter& end){
        badge::Store store(true);return writeRide(store,end,&checkpoint);
    });
    // A rider can select a train before the first fix starts the trip meter.
    // Save that selection and its forecast even with an empty history.
    auto pose=poseRecord(now,badge::RideCheckpoint::Pose,battery.soc);
    if(safe && routeAudit.pending)flightCardTick(now,true,true);
    bool recorded=rideMedia.checkpoint(now,safe,pose,checkpoint);
    flightCardStatus();
    Serial.printf("POWER checkpoint history=%u trip_bytes=%u log=%u\n",history,checkpoint.size,recorded);
    return recorded && (history || checkpoint.size);
}
void powerOff(bool emergency=false){
    if(!emergency && (view!=View::Power || offDrawn!=badge::OffPage::Battery))return;
    battery=h752::sample();redraw=true;if(h752::supply(battery)!=h752::Supply::Battery)return;
    if(emergency){
        if(!reserve.critical(battery,tripped))return;
        badge::phone::radio::stop();enduranceStop("reserve");
    }
    if(replay.active()){toggleReplay(millis());if(replay.active())return;}
    rtc::update(millis());
    if(!saveBeforeOff(emergency)){offAlert=badge::OffPage::SaveError;return;}
    // A charger may have arrived during the SD write. Leave the live page intact.
    battery=h752::sample();
    if(h752::supply(battery)!=h752::Supply::Battery || (emergency && !reserve.critical(battery,tripped)))return;
    badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};badge::drawOff(ink);ui.park();screen.paint(frame);
    Serial.println(emergency?"POWER reserve shutdown":"POWER user confirmed battery shutdown");peripheralsOff();
    bool sent=h752::switchOffBattery(emergency?reserve.Critical:-1); // check both USB indicators after ink settles
    if(sent){
        for(int i=0;i<60;++i){delay(200);int pg=h752::readReg(h752::Charger,11),bus=h752::readReg(h752::Charger,17);
            if(pg<0 || bus<0 || (pg&0xfc) || (bus&128))break;}
        // Still executing: a cable arrived or the switch failed. Restore the original path.
        h752::updateReg(h752::Charger,9,0x20,0);
    }
    peripheralsOn();battery=h752::sample();offAlert=badge::OffPage::SwitchError;
    Serial.println("POWER still on; ride remains open");
}
// Check only a fresh power poll, including the first poll after BOOT sleep.
bool reserveTick(uint32_t now){
    if(testOwns || bench.phase!=badge::Bench::Idle)return false;
    auto action=reserve.poll(now,battery,tripped,view,nav.lastMap,!ui.occupied(),replay.active());
    if(lowPower && (!reserve.retrying || action==reserve.Shutdown)){
        lowPower=false;gpsPower(true);redraw=true;
    }
    if(action==reserve.Stay)return false;
    if(action==reserve.Restore){enduranceStop("recovered");selectView(reserve.previous);return true;}
    if(action==reserve.SavePower){
        if(replay.active())toggleReplay(now);
        Serial.printf("POWER automatic Endurance soc=%d\n",battery.soc);
        selectView(View::Endurance);return true;
    }
    powerOff(true);
    // Hardware still running. Preserve RAM with a timed BOOT sleep before
    // retrying a failed save or switch. A charger releases the hold early.
    battery=h752::sample();
    if(reserve.critical(battery,tripped)){
        Serial.println("POWER retaining ride in RAM; retry in 120 s");
        reserve.defer(millis());lowPower=true;gpsPower(false);sleepNow();
    }
    return true;
}
