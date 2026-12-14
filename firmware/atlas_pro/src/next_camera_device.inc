// SPDX-License-Identifier: GPL-3.0-only
// Only the application task changes the train estimate and submits frames.
// It lends the open atlas to one worker until the next ink plane is complete.
void drainReceiver(uint32_t now);
void markerLayer(uint32_t now,const MapEstimate& solution,bool changed,bool manual);
namespace aheadMap {
badge::NextCamera job;
bool pending=false;
uint32_t checked=0,interval=600,attempts=0,hits=0,misses=0,drops=0,interrupted=0;
std::atomic<bool> done{false};
unsigned stackLeft=0;
void forget(){
    drops+=pending;pending=false;sdTerrain.discardNext();
}
void report(){
    Serial.printf("MAPNEXT tries=%u hits=%u misses=%u drops=%u aborted=%u pending=%u stack=%u\n",
                  attempts,hits,misses,drops,interrupted,pending,stackLeft);
}
void turn(uint32_t now,field::V train,badge::Page& ideal){
    if(pending && job.current(now,displayed,cameraRoute()) && job.fits(ideal,train) && sdTerrain.promote(job.page)){
        ideal=job.page;pending=false;++hits;
        Serial.printf("MAPNEXT hit age_ms=%u\n",now-job.at);
    }else{++misses;if(pending)forget();}
}
void render(void*){
    sdTerrain.prepare(relief,job.page);
    stackLeft=uxTaskGetStackHighWaterMark(nullptr);
    done.store(true);
    vTaskDelete(nullptr);
}
void consider(uint32_t now,field::Pose p){
    if(!sdOnly || now-checked<interval || (view!=View::Rail && view!=View::Terrain) || lowPower || testOwns ||
       bench.phase!=badge::Bench::Idle || redraw || retryPage || manualClear || refreshDue || touchMap || detached ||
       !sdTerrain.known || receiverBusy() || badge::phone::radio::active || ui.occupied())return;
    checked=now;interval=600;
    auto route=cameraRoute();
    if(pending){
        if(job.current(now,displayed,route) && sdTerrain.prepared(job.page))return;
        forget();
    }
    if(ESP.getFreePsram()<900000 || ESP.getMaxAllocHeap()<32768 ||
       !job.plan(displayed,p,view==View::Terrain,now,route,
            [&](uint32_t ms,field::Pose& pose){return cardAhead(pose,now,ms);}))return;

    uint32_t start=millis(),before=sdTerrain.readBytes,ticks=cadence.samples;
    interval=badge::NextCamera::Look; // One speculative attempt per predicted crossing.
    if(!sdTerrain.beginNext(relief,displayed))return;
    ++attempts;done.store(false);
    // The visible sheet stays immutable. Keep all other card clients on the
    // far side of the join, including the recorder, sky queries and remount.
    // Core 0 drives the panel almost continuously during animation. Use idle
    // time on the application core, below the marker, touch and UART tasks.
    if(xTaskCreatePinnedToCore(render,"atlas_next",24576,nullptr,tskIDLE_PRIORITY,nullptr,xPortGetCoreID())!=pdPASS){
        sdTerrain.finish(relief);forget();++interrupted;return;
    }
    bool stop=false;
    while(!done.load()){
        auto t=millis();
        if(!replay.active() && Serial1.available())drainReceiver(t);
        if(!stop && (ui.occupied() || digitalRead(0)==LOW || t-start>1500)){
            stop=true;sdTerrain.cancelNext();
        }
        if(!stop && t-lastTick>=40){
            lastTick=t;cadence.begin();auto t0=micros();auto live=positionAt(t);cadence.span(cadence.model,t0);
            if(!live.visible() || badge::followMargin(displayed.pixel(live.pose.p))<0){
                stop=true;sdTerrain.cancelNext();cadence.end=micros();
            }else markerLayer(t,live,false,false);
        }
        delay(1);
    }
    sdTerrain.finish(relief);
    pending=!stop && sdTerrain.prepared(job.page);
    if(!pending){++interrupted;forget();}else interval=600;
    Serial.printf("MAPNEXT ready=%d ms=%u bytes=%u ticks=%u stack=%u psram=%u\n",
        pending,unsigned(millis()-start),sdTerrain.readBytes-before,cadence.samples-ticks,stackLeft,ESP.getFreePsram());
}
}
