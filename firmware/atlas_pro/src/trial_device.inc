// SPDX-License-Identifier: GPL-3.0-only
// H752 binding. Included inside the application's anonymous namespace.
namespace btst=badge::trial;
btst::Nvs trialStore;btst::Head trialHead;btst::Run trialRun;btst::Stage trialStage;
btst::Result trialLast;btst::SleepResult trialSleep;btst::Peripherals loads;badge::TrialMap trialMap;
badge::TrialSchedule scheduleLoad;badge::Nmea trialNmea;uint32_t listenAt=0;int listenBaud=9600;bool uartMuted=false;
void trialListen(bool on){
    if(!on && !uartMuted){Serial1.end();pinMode(43,INPUT);pinMode(44,INPUT);uartMuted=true;}
    if(on && uartMuted){Serial1.setRxBufferSize(4096);Serial1.begin(listenBaud,SERIAL_8N1,44,43);uartMuted=false;}
}
unsigned trialNext=0;bool testOwns=false,touchPaused=false,panelPaused=false,testNapNext=false,restLater=false,restoreFault=false;
uint32_t restAt=0,clearBucket=0;const char* trialNote="";int trialState=-1;
void sleepNow(bool timerTest=false,bool testNap=false,bool resultRest=false,uint32_t seconds=3);
void present(uint32_t now,bool settle=false);
void changedView();
unsigned actualLight(){return ecoActive?0:testOwns?btst::Settings[btst::Plan[trialRun.step]].light:light.level;}
bool trialSafe(const h752::Sample& s){
    return h752::supply(s)==h752::Supply::Battery && !tripped && !lowPower && !(s.fault&0x7f) &&
        !(s.battery&0x0c40) && s.soc>=30 && s.soc<=100 && s.temp>=2782 && s.temp<=3132 && s.mv>=3500;
}
int trialAvailability(){
    return restoreFault?4:!swiss.ready()?3:h752::supply(battery)==h752::Supply::Usb?1:trialSafe(battery)?0:2;
}
const char* trialHint(char (&msg)[64]){
    int state=trialAvailability();
    if(state==1)return "Unplug USB to start a battery test.";
    if(state==2)return "Check battery power, temperature and charge (30%).";
    if(state==3)return "Map data unavailable.";
    if(state==4)return "Radio or clock still active. Restart the badge.";
    if(*trialNote)return trialNote;
    if(trialHead.valid() && !trialHead.closed){
        std::snprintf(msg,sizeof(msg),"%u / %u stages saved. Resume when ready.",trialNext,btst::Steps);return msg;
    }
    return "Ready on battery.";
}
bool restoreLoads(){
    scheduleLoad.stop();bool ok=loads.stop();
    if(panelPaused){screen.powerOn();screen.setIdleTimeout(5);ui.panelOff(false);panelPaused=false;}
    if(touchPaused){ok&=touch.begin();ui.touchEnabled(true);touchPaused=false;}return ok;
}
void restoreTrial(){
    bool hardware=restoreLoads();
    bool owned=testOwns;testOwns=trialRun.active=false;
    if(owned){
        analogWrite(11,light.duty());hardware&=gpsPower(!lowPower);
        trialListen(true);Serial1.updateBaudRate(baud);while(Serial1.available())Serial1.read();nmea={};batch={};fixTicks={};baudAt=millis();
        trip.wake(baudAt,baudAt-trialRun.began);trialMap.reset();
    }
    if(!hardware){restoreFault=true;trialNote="Hardware restore failed. Restart the badge.";}
    redraw=true;
}
void leaveTrial(const char* note){
    if(testOwns){trialNote=note;restoreTrial();}restLater=testNapNext=false;
}
void trialFault(const char* note){trialNote=note;leaveTrial(note);restLater=true;restAt=millis();}
bool writeStage(bool sealed){
    trialStage.sealed=sealed;trialStage.record(trialRun.result.rows[trialRun.step]);
    char key[8];btst::stageKey(key,trialRun.step);
    if(trialStore.put(key,trialStage))return true;
    trialFault("Storage error. Last checkpoint kept.");return false;
}
void loadTrial(){
    btst::Last last;if(trialStore.get("last",last))last.expand(trialLast);trialStore.get("sleep",trialSleep);
    btst::Nap nap;if(trialStore.get("napstart",nap) && (!trialSleep.valid() || nap.id!=trialSleep.id))
        trialNote="Sleep interrupted. Start again on battery.";
    if(trialStore.get("head",trialHead) && !trialHead.closed){
        trialNext=btst::recover(trialStore,trialHead,trialRun.result);
        if(trialNext==btst::Steps)trialLast=trialRun.result;
        if(trialNext==btst::Steps && trialSleep.valid() && trialSleep.id==trialHead.id){
            trialHead.closed=1;trialStore.put("head",trialHead);
        }
    }
}
void trialExport(){
    // Read durable rows even after reset. A partial row belongs only to its named attempt.
    if(!trialHead.valid())return;
    unsigned rows=0,samples=0;
    Serial.printf("BT2 begin id=%08lx version=1 steps=%u closed=%lu\n",(unsigned long)trialHead.id,btst::Steps,(unsigned long)trialHead.closed);
    for(unsigned i=0;i<btst::Steps;++i){
        char key[8];btst::stageKey(key,i);btst::Stage s;
        if(!trialStore.get(key,s) || s.id!=trialHead.id || s.index!=i)break;
        ++rows;samples+=s.n;auto r=s.row();Serial.printf("BT2 step=%u load=%s sealed=%u skip=%ld ms=%lu uWms=%llu frames=%lu paints=%lu bases=%lu draw_ms=%lu clears=%lu reads4k=%lu fixes=%lu sx=%d nmea=%u gps_fixes=%u first_fix_s=%d queries=%u cpu_mhz=%u work_hash=%u\n",
            i+1,btst::Settings[btst::Plan[i]].name,s.sealed,(long)r.skipped,(unsigned long)r.ms,(unsigned long long)r.uwMs,
            (unsigned long)r.work.frames,(unsigned long)r.work.paints,(unsigned long)r.work.bases,(unsigned long)r.work.drawMs,(unsigned long)r.work.clears,(unsigned long)r.reads,(unsigned long)r.fixes,int(s.reference),s.messages,s.gpsFixes,s.firstFixSec==UINT16_MAX?-1:int(s.firstFixSec),s.queries,s.cpu,s.signature);
        for(unsigned j=0;j<s.n;++j){auto a=s.raw[j];Serial.printf("BT2 sample=%u,%u,%u,%d,%u\n",i+1,a.age,a.mv(),a.ma(),a.frames());}
    }
    nvs_stats_t ns{};if(nvs_get_stats(nullptr,&ns)==ESP_OK)Serial.printf("BT2 storage free=%u used=%u total=%u\n",unsigned(ns.free_entries),unsigned(ns.used_entries),unsigned(ns.total_entries));
    Serial.printf("BT2 end rows=%u samples=%u\n",rows,samples);
}
void printNap(){
    btst::Nap n;if(trialStore.get("napstart",n))Serial.printf("BT2 nap_checkpoint id=%08lx boot=%08lx ms=%lu before_mAh=%ld latest_mAh=%ld\n",
        (unsigned long)n.id,(unsigned long)n.boot,(unsigned long)n.ms,(long)n.before,(long)n.latest);
    if(trialSleep.valid())Serial.printf("BT2 sleep id=%08lx ms=%lu before_mAh=%ld after_mAh=%ld\n",
        (unsigned long)trialSleep.id,(unsigned long)trialSleep.ms,(long)trialSleep.before,(long)trialSleep.after);
}
void startLoad(){
    if(!restoreLoads()){restoreFault=true;trialFault("Could not stop the previous load.");return;}
    unsigned i=trialRun.step;auto load=btst::Plan[i];auto cfg=btst::Settings[load];
    trialStage={};trialStage.id=trialHead.id;trialStage.index=i;
    if(cfg.gps)btst::Peripherals::deselect();else{trialListen(false);btst::Peripherals::releasePins();}
    if(!gpsPower(cfg.gps)){trialFault("Shared GPS supply check failed.");return;}
    badge::LightLevel level;level.restore(cfg.light);analogWrite(11,level.duty());
    if(load==btst::TouchOff){ui.touchEnabled(false);touch.sleep();touchPaused=true;}
    trialListen(cfg.gps);if(!uartMuted)while(Serial1.available())Serial1.read();trialNmea={};listenAt=millis();
    int err=loads.start(load);trialStage.reference=loads.reference;trialStage.cpu=getCpuFrequencyMhz();
    if(load==btst::Schedule && !scheduleLoad.start(annual.p,annual.len))err=-107;
    trialRun.result.rows[i]={};trialRun.result.rows[i].skipped=err;
    trialRun.enter(millis());clearBucket=0;redraw=true;
    if(!err)writeStage(false);
    Serial.printf("BT2 start step=%u load=%s hw=%d cpu=%u\n",i+1,cfg.name,err,getCpuFrequencyMhz());
}
void startTrial(bool sleepOnly){
    if(view!=View::BatteryTest || testOwns)return;
    battery=h752::sample();redraw=true;restLater=false;
    if(trialAvailability())return;
    stopBench();trialNote="";
    if(sleepOnly){sleepNow(false,true);return;}
    if(!trialStore.room()){trialNote="Internal storage is too full for a complete test.";return;}
    bool resume=trialHead.valid() && !trialHead.closed;
    if(!resume){btst::Head h;h.id=esp_random()|1u;if(!trialStore.put("head",h)){trialNote="Cannot save the test. Check internal storage.";return;}trialHead=h;}
    uint32_t now=millis();trialRun.start(now,trialHead.id);
    trialNext=btst::recover(trialStore,trialHead,trialRun.result);trialRun.step=trialNext;
    if(trialNext==btst::Steps){
        trialRun.active=false;trialLast=trialRun.result;
        if(!trialStore.put("last",btst::Last::from(trialLast))){trialFault("Cannot save results.");return;}
        testNapNext=true;return;
    }
#ifdef H752_GNSS_LAB
    interruptReceiverLab(now);
#endif
    rideEpochs={};sky={};rxProbe={};trip.pause(now);listenBaud=baud;testOwns=true;trialMap.reset();startLoad();
}
void trialUart(uint32_t now){
    if(uartMuted)return;
    badge::NavFix ignored;bool enabled=btst::Settings[btst::Plan[trialRun.step]].gps;
    while(Serial1.available()){char c=Serial1.read();if(enabled)trialNmea.feed(c,now,ignored);}
    if(!enabled)return;
    trialNmea.pull(now,ignored);trialStage.messages=std::min(trialNmea.good,65535u);
    trialStage.gpsFixes=std::min(trialNmea.fixes,65535u);
    if(trialNmea.fixes && trialStage.firstFixSec==UINT16_MAX)trialStage.firstFixSec=(now-trialRun.phaseAt)/1000;
    if((!trialNmea.good || now-trialNmea.lastGood>7000) && now-listenAt>=3500){
        listenBaud=badge::ReceiverLink::next(listenBaud);Serial1.updateBaudRate(listenBaud);listenAt=now;}
}
void trialReading(const h752::Sample& s,uint32_t now){
    if(!testOwns)return;
    if(!trialSafe(s)){trialFault("Stopped at a power or battery change.");return;}
    if(trialRun.result.rows[trialRun.step].skipped)return;
    btst::Sample p{now,s.mv,int(int16_t(s.ma)),{uint32_t(screen.framesCompleted()),work.paints,work.clears,work.bases,work.drawMs}};
    trialRun.sample(p);trialStage.add(now-trialRun.phaseAt,p);writeStage(false);
}
void trialStep(uint32_t now){
    if(!testOwns)return;
    auto& r=trialRun.result.rows[trialRun.step];
    if(!r.skipped && !trialRun.due(now))return;
    if(!r.skipped && r.ms<btst::MinMeasure){trialFault("Too few readings. Resume to repeat this stage.");return;}
    if(!writeStage(true))return;
    trialNext=trialRun.step+1;
    auto edge=trialRun.advance(now);
    if(edge==btst::Run::Next){startLoad();return;}
    if(edge==btst::Run::Done){
        trialLast=trialRun.result;restoreTrial();
        if(!trialStore.put("last",btst::Last::from(trialLast))){trialFault("Cannot save results. Stage logs are retained.");return;}
        if(!*trialNote)testNapNext=true;
    }
}
void trialShow(uint32_t now){
    if(!testOwns){
        int state=trialAvailability();if(!redraw && state==trialState)return;
        badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};char msg[64];
        bool pending=trialHead.valid() && !trialHead.closed;
        badge::drawTrial(ink,pending && trialNext?trialRun.result:trialLast,trialSleep,nav.sheet%3,!state,trialHint(msg),pending,pending?trialNext:0);
        trialState=state;present(now,true);redraw=false;
        Serial.printf("BT2 screen ready source=%d frames=%lu\n",state,(unsigned long)screen.framesCompleted());return;
    }
    if(trialRun.result.rows[trialRun.step].skipped)return;
    auto load=btst::Plan[trialRun.step];uint32_t age=now-trialRun.phaseAt;
    if(age>=btst::Minute)return;
    badge::CardInk ink{base,{faces[0],faces[1],faces[2]}};
    if(load==btst::SdRead && !loads.read(btst::poseSlot(age),trialRun.result.rows[trialRun.step].reads)){
        trialRun.result.rows[trialRun.step]={};trialRun.result.rows[trialRun.step].skipped=-106;return;
    }
    if(load==btst::Schedule){int n=scheduleLoad.lookup(book,age);if(n>=0){++trialStage.queries;trialStage.consume(scheduleLoad.rankStamp^uint32_t(n));}}
    auto f=trialMap.update(book,swiss,ink,frame,trialRun.step,age,[]{return millis();});
    trialRun.result.rows[trialRun.step].fixes+=f.fix;if(f.projection)trialStage.consume(f.projection);
    if(f.base){++work.bases;work.drawMs+=f.drawMs;}
    bool clear=load==btst::Clear && age/15000!=clearBucket;clearBucket=age/15000;
    if(clear)manualClear=true;
    if(f.paint || clear)present(now,f.base && (age<1000 || load==btst::PanelOff));
    if(f.base && load==btst::PanelOff){ui.panelOff(true);screen.setIdleTimeout(0);screen.powerOff();panelPaused=true;}
    redraw=false;
}
