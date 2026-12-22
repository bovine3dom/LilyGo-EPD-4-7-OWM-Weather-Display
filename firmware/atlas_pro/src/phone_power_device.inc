// SPDX-License-Identifier: GPL-3.0-only
// Included in assist. The phone must opt in on a manual clock sync. The
// existing Bluetooth page stays still throughout the discharge measurement.
static bool nightReady(int minimum){
    return sdOnly && ready && aid && panel.linked && view==View::Phone && !replay.active() && !ecoActive &&
        !testOwns && rail && !tripped && !lowPower && bench.phase==badge::Bench::Idle &&
        h752::batteryPercent(battery)>=minimum && battery.mv>=3500 && battery.temp>=2782 && battery.temp<=3132;
}
void reportNight(){
    NightResult result;
    if(!badge::trial::loadRecord("motion_night",result))return;
    Serial.printf("NIGHT id=%08x first_mAh=%u phases=%u\n",unsigned(result.id),result.first,result.count);
    for(unsigned i=0;i<result.count;++i){
        const auto& r=result.rows[i];
        Serial.printf("NIGHT phase=%u interval_ms=%u span_ms=%u remaining_mAh=%u sampled_ms=%u twice_mAms=%llu polls=%u replies=%u with_motion=%u blocks=%u radio_ms=%u\n",
            i+1,unsigned(NightRun::intervals[i]),unsigned(r.span),r.last,unsigned(r.sampled),
            (unsigned long long)r.twiceMaMs,r.polls,r.replies,r.withMotion,unsigned(r.blocks),unsigned(r.radioMs));
    }
}
// The radio callback can still own the queue until stop returns. Test scores
// measure transport only: keep them out of the estimator and trip replay.
static unsigned nightClose(){
    radio::stop();
    unsigned blocks=0;
    if(aid){
        auto& box=aid->queue.rolling;
        for(unsigned i=0;i<box.count;++i)blocks+=box.frames[i].count;
        box.count=aid->nextRolling=0;
    }
    return blocks;
}
void cancelNight(){
    if(!night.active)return;
    nightClose();night.active=false;
}
static void nightRest(){
    cancelNight();
    if(view==View::Phone && !tripped && !lowPower && h752::supply(battery)==h752::Supply::Battery)sleepNow();
}
static void nightTick(uint32_t now){
    if(!nightReady(30)){nightRest();return;}
    if(radio::active){
        bool done=radio::done;
        if(done && !replyAt)replyAt=now;
        const auto timeout=radio::request.timeout(now,radio::started,radio::requestedAt,radio::connected);
        if(!radio::failed && !radio::gone && now-radio::started<timeout && (!done || now-replyAt<800))return;
        bool ok=done && !radio::failed;
        unsigned blocks=nightClose();
        now=millis();night.delivered(now,ok,blocks,now-radio::started);
        return;
    }
    auto action=night.due(now);
    if(action==NightRun::Wait)return;
    if(action==NightRun::Abort || action==NightRun::Finish){nightRest();return;}
    if(action==NightRun::Seal){
        // Use the physical gauge, including the last fraction of a radio window.
        int remaining=h752::readReg(h752::Gauge,0x10,2);
        if(!night.seal(now,remaining) || !badge::trial::saveRecord("motion_night",night.result))nightRest();
        return;
    }
    static NightMark mark;
    bool send=action==NightRun::Send;
    if(send)mark=night.result.mark();
    replyAt=0;
    if(!radio::start(send?Sync:MotionOnly,false,false,send?nullptr:&aid->queue,false,false,send?&mark:nullptr))
        night.delivered(millis(),false,0,millis()-now);
}
