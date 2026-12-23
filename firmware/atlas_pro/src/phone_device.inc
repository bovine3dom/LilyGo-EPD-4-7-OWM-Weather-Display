// SPDX-License-Identifier: GPL-3.0-only
// Only the application task may start the controller or add an observation.
namespace assist {
using namespace badge::phone;
static Requests planner;
static SearchWindow window=SearchWindow::field();
static PhoneHistory history;
static RollingWindow motionWindow;
static bool newSample=false;
void tripReset(uint32_t now){history.resetTrip(now);motionWindow={};ecoPolicy.shock=0;window.pending=false;}
void receive(const Reply&,uint32_t,bool historical=false);
// PSRAM survives controller teardown and light sleep. New orbits can
// complete raw epochs from an earlier request on the same leg.
struct Assistance {
    SignalQueue queue;
    // Defer estimation until the radio is off. Yield to the UART, display
    // and journal between packets, including on a full retry queue.
    unsigned nextRolling=0;
    bool motionChanged=false;
    bool roll(){
        if(nextRolling>=queue.rolling.count)return false;
        auto& b=queue.rolling.frames[nextRolling++];
        if(replay.active())return true;
        uint32_t now=millis();
        b.trim(now,history.start);
        uint16_t used=cardRolling(b);
        motionChanged|=used!=0;
        if(nextRolling==queue.rolling.count && motionChanged && !detached && badge::mapView(view))redraw=true;
        if(rideMedia.room(1,badge::RawFlight::Reserve))flightAdd(b.record(bootId,now,used));
        Serial.printf("PHONE rolling samples=%u used=%u age_ms=%u elapsed_ms=%u\n",
                      b.count,__builtin_popcount(used),now-b.end,millis()-now);
        return true;
    }
    SignalStream stream;
    PhoneFusion fusion;
    CodeHistory codes;
    Historical old;
    bool dirty=false,forecastDirty=false;
    unsigned predictedPairs=0,phasePairs=0;
    struct Pending {
        SignalStream::Epoch e;
        uint32_t request,nearest;
        bool used,logged;
    };
    static constexpr unsigned Slots=64;
    Pending samples[Slots];
    RangePiece::Observation resolved[SignalStream::Epoch::Limit];
    unsigned first=0,count=0,expired=0,unrecorded=0;
    Pending& pending(unsigned i){return samples[(first+i)%Slots];}
    unsigned n=0,cursor=0,parts=0,pairs=0,used=0,skies=0,shadows=0;
    uint32_t peakUs=0;
#ifdef H752_GNSS_LAB
    badge::FlashSkyline scan;
    eur::CardSkyline terrain;
#endif
    void begin(){
        stream.begin();old={};n=cursor=parts=pairs=used=skies=shadows=peakUs=predictedPairs=phasePairs=0;
        expired=unrecorded=0;
        // Compact the ring in place. Each copy goes into an earlier slot.
        unsigned kept=0;
        for(unsigned i=0;i<count;++i)if(!pending(i).used){
            if(i!=kept)pending(kept)=pending(i);
            ++kept;
        }
        count=kept;
    }
    bool conditionSurvey(const Sky& s){
        if(!timedPath())return false;
        bool attempted=false;
        auto& path=cardRide->passage;
        auto& rf=cardRide->phoneRadio;
        bool changed=fusion.survey(path,s,rf,automaticRailMass(),radio::request.id);
#ifdef H752_GNSS_LAB
        // Explicitly listed but untracked directions provide weak negative
        // evidence only when the phone also reports tracked satellites.
        auto now=millis();
        auto files=sdTerrain.rideFiles();
        if(s.seen && rf.available(s.at) && !ecoActive && now-s.at<3500 &&
           !ui.waiting() && !receiverBusy() && files.refs && files.refs->sky.bytes){
            attempted=true;
            scan.reset();scan.missingPower=fusion.missingPower;
            for(unsigned j=0;j<s.n;++j){
                auto r=s.rays[j];scan.add(r.az*2,r.el,r.cn);
            }
            sdTerrain.beginFrame();
            if(terrain.condition(path,rf,scan,s.at,files,[]{return millis();},
                                 [&](){return ui.waiting() || millis()-now>=900;},radio::request.id)){
                changed=true;++shadows;
            }
            sdTerrain.finish(relief);
        }
#endif
        if(changed)cardRide->refreshWinner();
        return attempted;
    }
    void survey(){
        ++skies;
        auto& s=stream.sky;
        uint32_t delivered=millis(); // Terrain reads can finish after the next receiver epoch.
        bool attempted=conditionSurvey(s);
        if(rideMedia.room(SurveyPart::size(s.n),badge::RawFlight::Reserve))
            SurveyPart::write(bootId,delivered,radio::request.id,s,attempted,
                              [](const badge::FlightRow& r){flightAdd(r);});
        else ++unrecorded;
    }
    void forecasts(){
        if(queue.forecast.publish(stream.nav.forecast)){
            forecastDirty=true;cursor=0;
            auto& p=stream.nav.forecast;
            Serial.printf("PHONE forecast records=%d start=%u reference=%u\n",__builtin_popcount(p.mask),p.start,p.reference);
        }
    }
    void drain(){
        forecasts();
        SignalFrame f;
        while(queue.pop(f)){
            auto op=f.bytes[0];
            if(old.take(f)){
                auto now=millis();auto& r=old.fix;
                if(!old.network)receive(r,now,true);
                else if(!replay.active()){
                    badge::ProviderLocation p{r.stamp(),r.tick(),old.sample,r.lat,r.lon,r.radius,old.cached};
                    bool current=history.currentTrip(r,now);
                    if(rideMedia.room(1,badge::RawFlight::Reserve))
                        flightAdd(p.record(bootId,now,radio::request.id,current));
                    bool accepted=current && cardProvider(p,now,checkPrediction,radio::request.id);
                    newSample|=accepted;
                    Serial.printf("PHONE network radius=%.2f age_ms=%u cached=%d accepted=%d\n",
                                  p.radius,r.ageAt(now),p.cached,accepted);
                }
            }
            if(op>=0x28 && op<=0x2b)continue;
            auto event=stream.take(f);
            switch(event){
            case SignalStream::Codes:
                if(history.currentTrip(f.at-stream.epoch.at,f.at)){
                    if(count==Slots){
                        if(!pending(0).used)++expired;
                        first=(first+1)%Slots;--count;if(cursor)--cursor;
                    }
                    auto& s=pending(count++);s.e=stream.epoch;s.request=radio::request.id;
                    s.nearest=UINT32_MAX;s.used=s.logged=false;++n;
                }
                break;
            case SignalStream::Orbit:
            case SignalStream::Broadcast:
                ++parts;dirty=true;
                if(event==SignalStream::Orbit)cursor=0;
                if(rideMedia.room(1,badge::RawFlight::Reserve))
                    flightAdd(stream.broadcast(f,bootId,radio::request.id,event));
                break;
            case SignalStream::Survey:survey();break;
            default:break;
            }
        }
    }
    void range(bool final){
        while(cursor<count){
            auto& s=pending(cursor);auto& e=s.e;
            auto now=millis();
            if(!final && now-e.at<1500)return; // Allow a matching solution to arrive.
            ++cursor;
            if(s.used)continue;
            if(replay.active() || !history.currentTrip(now-e.at,now) || !codes.gap(e.utcMs)){
                s.used=true;continue;
            }
            s.nearest=std::min(s.nearest,history.nearest(e.utcMs));
            if((final || radio::done) && radio::reply.position()){
                auto& r=radio::reply;
                s.nearest=uint32_t(std::min<int64_t>(s.nearest,std::llabs(e.utcMs-r.stamp())));
            }
            bool ready=fusion.panel.prepare(e,stream.nav,[&](unsigned i,const auto& r){resolved[i]=r;});
            if(!ready && !final)continue;
            auto status=!s.nearest?RangeRecord::Shared:ready?RangeRecord::Eligible:RangeRecord::Unresolved;
            if(!s.logged || ready){
                if(rideMedia.room(RangeRecord::size(e.n),badge::RawFlight::Reserve)){
                    RangeRecord::write(bootId,now,s.request,e,resolved,status,s.nearest,
                                       [](const badge::FlightRow& r){flightAdd(r);});
                    s.logged=true;
                }else ++unrecorded;
            }
            if(!ready && e.n>=2 && s.nearest)continue;
            s.used=true;codes.applied(e.utcMs);
            if(!ready || !s.nearest)continue;
            ++pairs;predictedPairs+=fusion.panel.predictions>0;
            phasePairs+=fusion.panel.timed<2;
            if(!allocateJourney() || !cardRide->currentLeg(e.at))continue;
            auto start=micros();
            if(cardRide->ranges.keep(e.utcMs,e.at,s.nearest,resolved,e.n,s.request) && cardRide->useRange())++used;
            peakUs=std::max(peakUs,uint32_t(micros()-start));
            if(!final)return;
        }
    }
    void finish(){
        drain();cursor=0;range(true);
        Serial.printf("PHONE signals nav=%u ready=%u epochs=%u pairs=%u used=%u sky=%u shadows=%u lost=%u peak_us=%u predicted_pairs=%u expired=%u unrecorded=%u phase_pairs=%u\n",
            parts,stream.nav.ready(int64_t(time(nullptr))*1000),n,pairs,used,skies,shadows,queue.losses.load(),peakUs,predictedPairs,expired,unrecorded,phasePairs);
    }
};
static badge::MapBuf<Assistance> aid;
void reportOrbits(){
    if(!aid)return;
    auto& p=aid->stream.nav.forecast;
    auto& ack=rxProbe.assistance;
    Serial.printf("PHONE forecast stored=%d valid=%d start=%u reference=%u sent=%u live=%u init_ack=%u eph_ack=%u nak=%u nak_mask=%08x\n",
        __builtin_popcount(p.mask),p.covers(time(nullptr)),p.start,p.reference,receiverAid.sent,receiverAid.broadcasts,
        ack.init,ack.records,ack.rejected,ack.rejectMask);
    aid->stream.nav.inspect(millis(),int64_t(time(nullptr))*1000,
        [](unsigned sv,unsigned issue,unsigned parts,int active){
            Serial.printf("PHONE orbit G%02u issue=%u parts=%c%c%c active_issue=%d\n",
                sv,issue,parts&1?'1':'-',parts&2?'2':'-',parts&4?'3':'-',active);
        });
}
#include "phone_cache_device.inc"
static uint32_t lastCheck=0,replyAt=0;
static bool startupSync=false;
static void aidReceiver(uint32_t now){
#if defined(H752_ATLAS_PROFILE) && defined(H752_ACQUIRE_BENCH)
    if(skipStartupAid && now-receiverAid.powered<60000)return;
#endif
    if(!gpsClock.known || !rail || lowPower || tripped || testOwns || replay.active() ||
       bench.phase!=badge::Bench::Idle || receiverBusy() || rxProbe.family!=badge::ReceiverProbe::Casic ||
       !rxLink.verified || baud!=badge::ReceiverLink::Fast || now-nmea.lastGood>3000 || Serial1.available())return;
    badge::ReceiverAid::Hint h;
    if(sawCentre && hasFix){
        // Use the last measurement only. A map prediction must never act as
        // a new GNSS observation. Allow for travel since the measured time.
        h.lat=badge::card::RailChart::latitude(receiverCentre);
        h.lon=badge::card::RailChart::longitude(receiverCentre);
        h.uncertainty=hypotf(std::max(100.f,lastRadius),.10f*(now-lastFix));
    }
    using Watch=badge::ReceiverTime;
    static Watch::Budget budget; // Retain across Endurance supply cycles.
    auto& clock=receiverAid.clock;
    auto utcMs=badge::clockUs()/1000;
    if(!receiverAid.sending() && now-receiverAid.powered>=1200){
        auto action=clock.check(budget,now,utcMs,nmea.ggaAt(),nmea.ggaUtcMs,
            nmea.measuredGga || nmea.fixes,nmea.quality==0 && nmea.used==0,receiverAid.hotSent,[&](){
                badge::PcfClock p;
                return rtc::configured && rtc::read(p) && p.utc() && std::llabs(p.utc()-utcMs/1000)<=3;
            });
        if(action!=Watch::None){
            Serial.printf("RXTIME stage=%u tod_diff_ms=%ld action=%s init_ack=%u\n",clock.stage,long(clock.skew),
                action==Watch::Seed?"seed":action==Watch::Hot?"hot":
                action==Watch::Verified?"verified":"failed",rxProbe.assistance.init);
            if(action==Watch::Seed){
                uint8_t ini[66];badge::ReceiverAid::initial(ini,utcMs,h);Serial1.write(ini,sizeof ini);return;
            }
            if(action==Watch::Hot){
                // Restart the receiver alone. Keep the UART settings and the
                // journey. Reissue the cached forecast after the new epoch.
                Serial1.print("$PCAS10,0*1C\r\n");
                Serial1.flush(true);baudAt=now;rxLink.changed();rxWindow.reset(rxCounts());
                receiverAid.slot=receiverAid.issued=receiverAid.next=0;
                return;
            }
        }
    }
    if(!aid || clock.waiting)return;
    bool busy=receiverAid.sending();
    receiverAid.tick(aid->stream.nav,now,utcMs,h,nmea.measuredGga,
        [](const uint8_t* b,size_t n){
            if(n==82)rxProbe.assistance.sending(b[74]);
            Serial1.write(b,n);
        });
    if(!busy && receiverAid.sending())Serial.printf("RXAID start=%u position=%u\n",receiverAid.slot,receiverAid.positioned);
    if(busy && !receiverAid.sending())Serial.printf("RXAID sent=%u live=%u fixed=%d\n",
        receiverAid.sent,receiverAid.broadcasts,nmea.measuredGga);
}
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
// Record the final link stage even if Android never reads the request.
// Keep transport results separate from GPS outcomes in the reply log.
static bool usbCheck=false;
void linkWindow(Kind kind,LinkEnd result){
    if((kind!=Locate && kind!=CheckCache && kind!=MotionOnly) || replay.active())return;
    uint32_t now=millis();
    bool fresh=false;
    if(result!=LinkEnd::StartFailed && radio::queue){
        auto& box=radio::queue->rolling;
        for(unsigned i=0;i<box.count;++i)fresh|=now-box.frames[i].end<60000;
    }
    motionWindow.result(now,result==LinkEnd::Delivered,fresh);
    bool opened=result!=LinkEnd::StartFailed;
    auto delayMs=[&](uint32_t t){return opened && t?int32_t(t-radio::started):-1;};
    badge::FlightRow row;
    row.kind=badge::FlightRow::PhoneWindow;row.ms=now;row.boot=bootId;row.view=uint8_t(view);
    if(gpsClock.known)row.utc=uint32_t(time(nullptr));
    row.flags=kind;row.quality=int8_t(result);row.tod=opened?radio::request.id:0;
    row.age=opened?now-radio::started:0;
    row.x=delayMs(radio::advertisedAt);row.y=delayMs(radio::connectedAt);row.chain=delayMs(radio::requestedAt);
    row.signal=usbCheck?1:0;
    Serial.printf("PHONE link usb=%u kind=%u result=%u adv_ms=%d connected_ms=%d read_ms=%d end_ms=%u\n",
                  unsigned(usbCheck),unsigned(kind),unsigned(result),int(row.x),int(row.y),int(row.chain),unsigned(row.age));
    if(!rideMedia.room(1,badge::RawFlight::Reserve))return;
    if(cardRide){
        row.date=cardRide->ranges.graphEpochs;row.station=cardRide->ranges.graphPasses;
    }
    flightAdd(row);
}
#include "phone_power_device.inc"
void launch(Kind kind,bool background,bool diagnostic){
    if(radio::active)return;
    usbCheck=diagnostic && kind==CheckCache;
    newSample=false;
    if(!usbCheck && (kind==Locate || kind==CheckCache))planner.start(kind,millis());
    const bool eligible=sdOnly && kind!=Pair;
    if(eligible){loadCache();allocate();}
    bool need=eligible && kind!=CheckCache && kind!=MotionOnly && aid && (kind==Sync || !gpsClock.known ||
        !aid->stream.nav.forecast.covers(time(nullptr)+3000));
    auto signals=eligible && aid && (kind==Locate || kind==CheckCache || kind==MotionOnly || need)?aid.get():nullptr;
    if(signals){
        while(signals->roll()){} // A manual request can interrupt a delivery.
        signals->nextRolling=signals->queue.rolling.count=0;
        signals->motionChanged=false;
        if(kind!=MotionOnly)signals->begin();
    }
    if(eligible)startupSync=true;
    if(testOwns || tripped || lowPower || replay.active() || bench.phase!=badge::Bench::Idle ||
       !radio::start(kind,false,kind==Locate && !background,signals?&signals->queue:nullptr,need,
                     kind==Sync && !background && nightReady(70))){
        if(!usbCheck && (kind==Locate || kind==CheckCache))planner.result(kind,millis(),false,false);
        linkWindow(kind,LinkEnd::StartFailed);
        if(kind!=MotionOnly)state(Error);
        return;
    }
    if(kind==Locate || kind==CheckCache || kind==MotionOnly)
        radio::onStop=[](LinkEnd result){linkWindow(radio::request.kind,result);};
    automatic=background;advertised=false;replyAt=0;
    if(kind!=MotionOnly)state(Search);
}
#ifdef H752_WIDE_TRIAL
// Exercise discovery, encryption and the cache reply without requesting GPS
// or training the scheduler on manually selected sampling intervals.
void cacheProbe(){
    static uint32_t last=0;
    auto now=millis();
    if(!sdOnly || !ready || !panel.enabled || !panel.linked || radio::active || ui.occupied() ||
       !screen.isIdle() || ecoActive || testOwns || tripped || lowPower || replay.active() ||
       bench.phase!=badge::Bench::Idle || h752::supply(battery)!=h752::Supply::Usb ||
       (last && now-last<40000)){Serial.println("PHONE check busy");return;}
    last=now;launch(CheckCache,true,true);
}
#endif
// Binding, forgetting a device and manual clock sync belong to the phone
// page. GPS and automatic transfers belong to the running journey.
void screenChange(){
    cancelNight();
    if(radio::active && radio::request.followsJourney(automatic))return;
    radio::stop();
    if(view==View::Phone)restore();
}
void open(){
    radio::stop();restore();
}
void button(badge::Target target){
    using badge::Tap;
    if(night.active){cancelNight();restore();return;}
    if(target.i!=panel.edition)return; // A tap on an older frame cannot accept new digits.
    if(radio::active && (target.tap==Tap::PhoneFix || target.tap==Tap::PhoneAuto))return;
    if(target.tap==Tap::PhoneFix){
        if(panel.linked && panel.enabled && panel.controls())launch(Locate);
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
void recordReply(const Reply& r,uint32_t now,bool useful,bool historical=false){
    auto req=radio::request;
    if(req.kind==Pair || !rideMedia.room(useful?2:1))return;
    auto row=flightBase(now,19);
    r.delivery(row,req,useful);
    if(historical)row.flags|=3; // Type 19, low bits 3: separate cached observation.
    else if(req.raw){
        row.flags|=32;
        row.speed=aid->parts;row.planned=aid->stream.nav.ready(r.utcMs);row.predicted=aid->n;
        row.course=aid->pairs;row.delay=aid->used;row.spread=aid->skies;
        row.run=aid->shadows;row.station=aid->peakUs;row.date=aid->queue.losses.load();
    }
    flightAdd(row);
}
void receive(const Reply& r,uint32_t now,bool historical){
    if(!r.complete || replay.active())return;
    const bool localFresh=hasFix && now-lastFix<15000;
    auto utc=r.utcMs+uint32_t(now-r.at);
    if(!historical && (!gpsClock.known || !localFresh)){
        if(!gpsClock.known || std::llabs(utc-badge::clockUs()/1000)>3000){
            if(badge::setClockUs(utc*1000))gpsClock.known=rtc::pending=true;
            else state(Error);
        }
        for(unsigned i=0;i<zones.count();++i)if(zoneKey(zones.name(i))==r.zone){
            if(zones.offset(i,utc/1000)!=badge::WorldZones::Unknown)
                zone.handset(i,radio::request.kind!=Locate);
            break;
        }
        rtc::update(now);
    }
    bool useful=sdOnly && history.currentTrip(r,now) && history.insert(r);
    newSample|=useful;
    bool newest=useful && r.advances(hasFix,lastFix);
    bool forward=newest && !historical;
    Serial.printf("PHONE %s radius=%.2f age_ms=%u accepted=%d reason=%u detail=%u delayed=%u\n",
                  historical?"history":"reply",r.radius,r.ageAt(now),useful,unsigned(r.reason),
                  unsigned(r.detail),useful && !forward);
    if(!historical && radio::request.kind==Locate){
        if(!r.radius)state(outcome(r.reason),r.detail);
        else state(sdOnly?Located:Stale);
    }
    recordReply(r,now,useful,historical);
    if(!useful)return;
    int64_t stamp=r.stamp();
    badge::NavFix f;
    f.lat=r.lat*1e-7;f.lon=r.lon*1e-7;f.hasPrecision=true;
    f.sigma=ridebook::PositionNoise::android(r.radius);
    f.utc=stamp%86400000;f.unixSeconds=stamp/1000;
    f.hasSpeed=r.speed!=65535;f.hasCourse=r.bearing!=255;f.uncertainty=r.uncertainty;
    if(f.hasSpeed)f.speed=r.speed*.01f;
    if(f.hasCourse)f.course=r.bearing*2;
    phoneObservation(f,r.tick(),now,historical,radio::request.id);
}
// Store the values *before* opening the link. Retain every request and
// sample the wait decisions once a minute, below raw evidence priority.
void decisionLog(uint32_t now,uint32_t age,const Decision& d,bool retry,SearchWindow::Offer offer){
    static uint32_t last=0;
    if(d.action==Decision::Wait && !offer.reviewed && last && now-last<60000)return;
    if(!rideMedia.room(1,badge::RawFlight::Reserve))return;
    last=now;
    Serial.printf("PHONE plan view=%u action=%u age_ms=%u gps=%.2f check=%.2f waits_ms=%u,%u\n",
                  unsigned(view),unsigned(d.action),age,d.gps,d.cheap,d.gpsWait,d.cheapWait);
    auto r=flightBase(now,badge::FlightRow::AssistDecision);
    if(gpsClock.known)r.utc=uint32_t(time(nullptr));
    r.flags=unsigned(d.action)|(retry?4:0)|(ecoActive?8:0)|(offer.wait?16:0)|(offer.reviewed?32:0);
    if(offer.wait)r.course=(offer.wait+999)/1000;
    if(offer.reviewed){r.quality=offer.departure;r.signal=offer.exit;}
    r.age=age;r.chain=d.gpsWait;r.prior=d.cheapWait;
    r.x=lroundf(d.gps*10);r.y=lroundf(d.cheap*10);
    r.speed=lroundf(d.surprise*1000);r.planned=lroundf(d.call*1000);r.predicted=lroundf(d.opening*1000);
    r.spread=std::min(65534L,lroundf(d.risk));r.delay=std::min(32767L,lroundf(d.opportunity*10));
    flightAdd(r);
}
void tick(uint32_t now){
    if(night.active){nightTick(now);return;}
    aidReceiver(now);
    if(radio::active){
        if(lowPower || tripped || !rail || testOwns || replay.active() || bench.phase!=badge::Bench::Idle ||
           (view!=View::Phone && !radio::request.followsJourney(automatic))){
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
        if(radio::request.forecast && !radio::request.raw)aid->forecasts();
        if(radio::request.raw || radio::request.history){
            aid->drain();
            if(radio::request.raw)aid->range(false);
            now=millis();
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
        radio::stop(ok?LinkEnd::Delivered:radio::failed?LinkEnd::RadioError:
                    radio::gone?LinkEnd::Disconnected:expired?LinkEnd::Expired:LinkEnd::Cancelled);
        if(kind==MotionOnly)return; // The closing clock is a receipt, not a GPS or time update.
        if(radio::request.forecast)aid->forecasts();
        if(kind==CheckCache && radio::request.history)aid->drain();
        if(radio::request.raw){aid->finish();saveCache();}
        else if(radio::request.forecast && aid->count)aid->range(true);
        if(radio::request.raw || radio::request.forecast)reportOrbits();
        const auto& r=radio::reply;
        if(!usbCheck && (kind==Locate || kind==CheckCache))
            planner.result(kind,millis(),ok,newSample,r.checked,r.reason);
        if(ok){
            state(Received);receive(r,millis());
            if(r.night && nightReady(70))night.start(millis(),radio::request.id);
        }
        else state(kind==Pair && panel.linked?Ready:expired?Timeout:Error);
        return;
    }
    if(aid && aid->roll())return;
    if(!loaded)loadCache();
    if(aid && aid->dirty && gpsClock.known && !replay.active()){
        static uint32_t retry=0;
        if(!retry || int32_t(now-retry)>=0){retry=now+60000;saveCache();}
    }
    if(!panel.enabled || now-lastCheck<2000 || !sdOnly || splash ||
       (view==View::Phone && !panel.controls()) ||
       replay.active() || lowPower || tripped || receiverBusy() || testOwns || bench.phase!=badge::Bench::Idle ||
       ui.occupied() || battery.soc<=badge::BatteryReserve::Critical || battery.soc>100 || !rail)return;
    lastCheck=now;
    // In Endurance share an existing retry window. Leave its nap deadlines intact.
    bool retry=ecoActive && ecoPolicy.attempt && ecoPolicy.misses && !ecoPolicy.got;
    if(ecoActive && !retry)return;
    uint32_t loss=hasFix?now-lastFix:now;
    // Bootstrap a cold receiver once per boot. This is a clock and data
    // request only; it cannot start the phone GPS or consume its budget.
    if(!startupSync && !ecoActive && now>=6000 && !hasFix && !nmea.measuredGga &&
       (!aid || !aid->stream.nav.forecast.covers(time(nullptr)))){
        launch(Sync,true);return;
    }
    // Reuse a single real map query. Skip expensive geometry while
    // both links cool down, except for the periodic diagnostic sample.
    static uint32_t reviewed=0;
    bool rolling=view!=View::Phone && motionWindow.due(now,loss,timedPath() && !cardRide->connection.active,ecoActive);
    if(!rolling && planner.gps.remaining(now) && planner.checkWait(now) && now-reviewed<60000)return;
    reviewed=now;
    auto estimate=positionAt(now);
    auto scene=ecoScene(now,estimate);
    auto d=planner.decide(now,loss,scene,prediction(estimate),ecoPolicy.surpriseLevel(now),retry);
    SearchWindow::Offer offer;
#ifdef H752_JOINT_TRIAL
    offer=window.plan(d,planner,cardRide?&cardRide->passage:nullptr,estimate,now,loss,retry);
#endif
    decisionLog(now,loss,d,retry,offer);
    if(d.action==Decision::Search)launch(Locate,true);
    else if(d.action==Decision::Check)launch(CheckCache,true);
    else if(rolling && !estimate.train.pastEnd && RollingWindow::fits(d.gpsWait,d.cheapWait,offer.wait))
        launch(MotionOnly,true);
}
}
