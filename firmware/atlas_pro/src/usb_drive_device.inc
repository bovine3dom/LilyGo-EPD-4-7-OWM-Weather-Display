// SPDX-License-Identifier: GPL-3.0-only
// This runs on the application task after the next-camera worker has joined.
using badge::DrivePage;
DrivePage driveDrawn=DrivePage::Connect;
bool driveFailed=false;
DrivePage driveState(){
    if(replay.active())return DrivePage::Replay;
    if(h752::supply(battery)!=h752::Supply::Usb)return DrivePage::Connect;
    if(driveFailed)return DrivePage::Failed;
#ifdef H752_MOTION_BUILD
    if(motionBuild::job.mask)return DrivePage::Busy;
#endif
    if(!ready || !rail || lowPower || tripped || testOwns || bench.phase!=badge::Bench::Idle ||
       !sdTerrain.closed() || badge::card::RideDisk::self().raw!=0xff)return DrivePage::Busy;
    return DrivePage::Ready;
}
void driveInk(DrivePage page){
    badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};
    badge::drawDrive(ink,page);screen.paint(frame);
    while(!screen.isIdle())delay(2);
}
void shareCard(bool write,bool probe=false){
    redraw=true;
    battery=h752::sample();
    if(view!=View::UsbDrive || driveDrawn!=DrivePage::Ready || driveState()!=DrivePage::Ready)return;
    badge::phone::radio::stop();
    rtc::update(millis());
    if(!saveBeforeOff(false) || routeAudit.pending || rideMedia.pending ||
       (rideMedia.recording() && !rideMedia.verified())){driveFailed=true;return;}
    battery=h752::sample();
    if(driveState()!=DrivePage::Ready)return;
    if(!badge::drive::open(write)){driveFailed=true;return;}

    // From here to restart, the USB task has exclusive access to the card.
    ui.park();driveInk(write?DrivePage::Write:DrivePage::Read);
    Serial.println(write?"DRIVE read-write":"DRIVE read-only");
    detachUsbData();Serial.end();delay(200);
    if(!badge::drive::start()){
        driveInk(DrivePage::StartError);delay(2500);badge::drive::finish();
    }
    unsigned absent=0;uint32_t start=millis();
    while(!badge::drive::ejected()){
        delay(300);
        // A suspended host still owns its mount. Only physical removal
        // or a successful SCSI eject releases the card.
        absent=h752::supply(h752::sample())==h752::Supply::Battery?absent+1:0;
        if(absent>=3)break;
        if(probe && !write && millis()-start>=90000)break;
    }
    badge::drive::finish();
}
