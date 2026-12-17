// SPDX-License-Identifier: GPL-3.0-only
// Only the application task may start the controller or add an observation.
namespace assist {
using namespace badge::phone;
static Planner planner;
static PhoneHistory history;
void tripReset(uint32_t now){history.resetTrip(now);}
void receive(const Reply&,uint32_t,bool historical=false);
// PSRAM survives controller teardown and light sleep. Raw times live for
// one exchange. A later subframe can complete an earlier pair in that burst.
struct Assistance {
    SignalQueue queue;
    SignalStream stream;
    PhoneFusion fusion;
    Historical old;
    bool dirty=false,forecastDirty=false;
    unsigned predictedPairs=0;
    struct Pending {SignalStream::Epoch e;bool used=false;};
    Pending samples[64];
    unsigned n=0,cursor=0,parts=0,pairs=0,used=0,skies=0,shadows=0;
    uint32_t peakUs=0;
#ifdef H752_GNSS_LAB
    badge::FlashSkyline scan;
    eur::CardSkyline terrain;
#endif
    void begin(){
        stream.begin();old={};n=cursor=parts=pairs=used=skies=shadows=peakUs=predictedPairs=0;
    }
    void survey(){
        auto& s=stream.sky;++skies;
        if(!timedPath())return;
        auto& path=cardRide->passage;
        bool changed=fusion.survey(path,s);
#ifdef H752_GNSS_LAB
        // Explicitly listed but untracked directions provide weak negative
        // evidence only when the phone also reports tracked satellites.
        auto now=millis();
        auto files=sdTerrain.rideFiles();
        if(s.seen && fusion.rf.available(s.at) && !ecoActive && now-s.at<3500 &&
           !ui.waiting() && !receiverBusy() && files.refs && files.refs->sky.bytes){
            scan.reset();scan.missingPower=fusion.missingPower;
            for(unsigned j=0;j<s.n;++j){
                auto r=s.rays[j];scan.add(r.az*2,r.el,r.cn);
            }
            sdTerrain.beginFrame();
            if(terrain.condition(path,fusion.rf,scan,s.at,files,[]{return millis();},
                                 [&](){return ui.waiting() || millis()-now>=900;})){
                changed=true;++shadows;
            }
            sdTerrain.finish(relief);
        }
#endif
        if(changed)cardRide->refreshWinner();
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
            if(old.take(f))receive(old.fix,millis(),true);
            if(op==0x2a || op==0x2b)continue;
            auto event=stream.take(f);
            switch(event){
            case SignalStream::Codes:
                if(n<64 && stream.epoch.n>=2){
                    auto& s=samples[n++];s.e=stream.epoch;s.used=false;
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
        // Temper adjacent raw callbacks. A co-delivered Android solution
        // already includes its own satellite measurements.
        while(cursor<n){
            auto& s=samples[cursor];
            if(!final && millis()-s.e.at<1500)return;
            ++cursor;
            auto same=[&](const Reply& r){return r.complete && r.radius &&
                (std::llabs(s.e.utcMs-(r.utcMs-r.age))<750 ||
                 std::abs(int32_t(s.e.at-(r.at-r.age)))<750);};
            if(s.used || (final && same(radio::reply)))continue;
            if(!fusion.panel.prepare(s.e,stream.nav))continue;
            s.used=true;++pairs;predictedPairs+=fusion.panel.predictions>0;
            if(!timedPath())continue;
            float gap=-1;
            for(unsigned i=0;i<n;++i)if(samples[i].used && &samples[i]!=&s){
                float dt=std::llabs(samples[i].e.utcMs-s.e.utcMs)*.001f;
                gap=gap<0?dt:std::min(dt,gap);
            }
            auto start=micros();
            if(fusion.ranges(cardRide->passage,s.e.at,gap)){cardRide->refreshWinner();++used;}
            peakUs=std::max(peakUs,uint32_t(micros()-start));
            if(!final)return; // At most one geometry pass per display tick.
        }
    }
    void finish(){
        drain();range(true);
        Serial.printf("PHONE signals nav=%u ready=%u epochs=%u pairs=%u used=%u sky=%u shadows=%u lost=%u peak_us=%u predicted_pairs=%u\n",
            parts,stream.nav.ready(int64_t(time(nullptr))*1000),n,pairs,used,skies,shadows,queue.losses.load(),peakUs,predictedPairs);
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
            Serial.printf("RXTIME stage=%u skew_ms=%ld action=%s init_ack=%u\n",clock.stage,long(clock.skew),
                action==Watch::Seed?"seed":action==Watch::Hot?"hot":action==Watch::Cold?"cold":
                action==Watch::Verified?"verified":"failed",rxProbe.assistance.init);
            if(action==Watch::Seed){
                uint8_t ini[66];badge::ReceiverAid::initial(ini,utcMs,h);Serial1.write(ini,sizeof ini);return;
            }
            if(action==Watch::Hot || action==Watch::Cold){
                // Restart the receiver alone. Keep the UART settings and the
                // journey. Reissue the cached forecast after the new epoch.
                Serial1.print(action==Watch::Hot?"$PCAS10,0*1C\r\n":"$PCAS10,2*1E\r\n");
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
void launch(Kind kind){
    if(radio::active)return;
    const bool eligible=sdOnly && kind!=Pair;
    if(eligible){loadCache();allocate();}
    bool need=eligible && aid && (kind==Sync || !gpsClock.known ||
        !aid->stream.nav.forecast.covers(time(nullptr)+3000));
    auto signals=eligible && aid && (kind==Locate || need)?aid.get():nullptr;
    if(signals)signals->begin();
    if(eligible)startupSync=true;
    if(testOwns || tripped || lowPower || replay.active() || bench.phase!=badge::Bench::Idle ||
       !radio::start(kind,false,kind==Locate && view==View::Phone,signals?&signals->queue:nullptr,need)){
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
    if(radio::active && (target.tap==Tap::PhoneFix || target.tap==Tap::PhoneAuto))return;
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
    f.hasSpeed=r.speed!=65535;f.hasCourse=r.bearing!=255;
    if(f.hasSpeed)f.speed=r.speed*.01f;
    if(f.hasCourse)f.course=r.bearing*2;
    if(forward)observeFix(f,r.tick(),true);
    else{
        auto reading=badge::rideReading(f,r.tick(),book.project(f.lon,f.lat),{},regions.active());
        reading.fromPhone=true;
        if(f.hasCourse){
            float angle=f.course*(PI/180);reading.course={sinf(angle),cosf(angle)};
        }
        // A cold badge can acquire a rail prior from a cached position.
        // Keep its actual age for search, power and motion decisions.
        if(newest){receiverCentre=reading.raw;lastRadius=f.sigma;sawCentre=hasFix=true;lastFix=reading.tick;}
        flightFix(reading);
        cardObserve(reading,false,true,now);
    }
    redraw=true;
}
void tick(uint32_t now){
    aidReceiver(now);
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
        if(radio::request.forecast && !radio::request.raw)aid->forecasts();
        if(radio::request.raw){
            aid->drain();aid->range(false);now=millis();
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
        if(radio::request.forecast)aid->forecasts();
        if(radio::request.raw){aid->finish();saveCache();}
        if(radio::request.raw || radio::request.forecast)reportOrbits();
        if(kind==Locate)planner.result(ok,millis());
        else if(ok)planner.misses=0;
        const auto& r=radio::reply;
        if(ok){state(Received);receive(r,millis());}
        else state(kind==Pair && panel.linked?Ready:expired?Timeout:Error);
        return;
    }
    if(!loaded)loadCache();
    if(aid && aid->dirty && gpsClock.known && !replay.active()){
        static uint32_t retry=0;
        if(!retry || int32_t(now-retry)>=0){retry=now+60000;saveCache();}
    }
    if(!panel.enabled || now-lastCheck<2000 || !sdOnly || !badge::mapView(view) || splash ||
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
        launch(Sync);return;
    }
    if(!planner.due(now,loss,true,retry))return;
    auto scene=ecoScene(now);
    if(scene.model && scene.trusted && scene.tunnel.bore && !scene.open)return;
    bool useful=!scene.visible || !scene.model || !std::isfinite(scene.sigma) ||
        scene.sigma>=300 || ecoPolicy.surprising(now);
    if(planner.due(now,loss,useful,retry)){planner.start(now);launch(Locate);}
}
}
