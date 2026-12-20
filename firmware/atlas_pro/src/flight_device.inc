// SPDX-License-Identifier: GPL-3.0-only
struct FlightIO {
    const esp_partition_t* p=nullptr;
    bool safe(){auto a=esp_ota_get_running_partition(),b=esp_ota_get_boot_partition();
        p=esp_partition_find_first(ESP_PARTITION_TYPE_APP,ESP_PARTITION_SUBTYPE_APP_OTA_1,"app1");
        return a && b && p && a->subtype==ESP_PARTITION_SUBTYPE_APP_OTA_0 && a->address==0x10000 && b->address==a->address &&
            !p->encrypted && p->address==0x650000 && p->size==0x640000 && ESP.getFlashChipSize()==0x1000000;}
    bool read(unsigned at,void* out,unsigned n){if((at&65535)==0)delay(1);return p && esp_partition_read(p,at,out,n)==ESP_OK;}
    bool write(unsigned at,const void* in,unsigned n){return p && at>=0x240000 && esp_partition_write(p,at,in,n)==ESP_OK;}
};
badge::FlightLog<FlightIO> flight;badge::card::RideCard rideCard;badge::RideMedia<decltype(flight),decltype(rideCard)> rideMedia(flight,rideCard);
void flightCardStatus(){Serial.printf("SDRIDE state=%s synced=%u pending=%u flash_only=%u failures=%u lost_pending=%u free_mib=%u free_known=%s io_ms=%u result=%s fr=%d folder=%08lx file=%08lx bytes=%lu\n",
    rideMedia.state(),rideMedia.synced,rideMedia.pending,rideMedia.localOnly,rideMedia.errors,rideMedia.lost,rideCard.freeMiB,rideCard.exact?"reported":"lower-bound",rideCard.lastMs,rideCard.reason,rideCard.result,(unsigned long)rideCard.folder(),(unsigned long)rideCard.file(),(unsigned long)rideCard.size());}
eur::RouteAudit routeAudit;
void startRouteAudit(){
    if(liveAudit)return;
    routeAudit.buffer=(badge::FlightRow*)ps_malloc(routeAudit.Slots*sizeof(badge::FlightRow));
    if(!routeAudit.buffer)return;
    routeAudit.clock=[](){return uint32_t(millis());};
    routeAudit.boot=bootId;liveAudit=&routeAudit;
    if(cardRide && !replay.active())cardRide->passage.audit=liveAudit;
}
void flightCardTick(uint32_t now,bool safe,bool force=false){
    // Feed the normal writer only until its ordinary flush threshold.
    // A forced save can span several batches after a large search.
    do{
        if(safe)routeAudit.drain(rideMedia);
        if(rideMedia.tick(now,safe,force))flightCardStatus();
    }while(force && safe && routeAudit.pending && rideMedia.verified() && !rideMedia.pending);
}
// Reuse the periodic map query before the next sky report changes it.
// The card queue owns a copy before another query can reuse the density.
badge::FlightForecast forecasts;
void flightForecast(uint32_t now,const MapEstimate* e){
    if(!sdOnly || !ready || !rail || lowPower || tripped || replay.active() || !rideMedia.recording() || !forecasts.due(now))return;
    badge::FlightRow h;h.boot=bootId;h.ms=now;h.view=uint8_t(view);h.line=0;
    if(gpsClock.known){
        int64_t stamp=badge::clockUs()/1000-uint32_t(millis()-now);
        if(badge::GpsClock::valid(stamp/1000)){h.utc=stamp/1000;h.tod=stamp%1000;}
    }
    h.age=hasFix?now-lastFix:UINT32_MAX;
    h.flags=16|(ecoActive?32:0);
    if(cardRide){
        if(cardRide->manual)h.flags|=1;
        h.candidates=std::min(cardRide->page.total,65535u);
        badge::FlightForecast::routes(h,cardRide->passage,e);
        if(cardRide->connection.active)h.line=-1; // explicit off-rail interval, including a gap
    }
#ifdef H752_DEPARTURE_TRIAL
    // With no service keys the four words are available for the
    // departure trial. Record clock priors before the speed response.
    if(!h.line && cardNet && !timedPath() && e && e->visible() && e->axes.graph==cardNet.get()){
        float seen=cardNet->observedStand();
        auto model=ridebook::departureTrial();
        h.date=0x31545044; // DPT1
        h.station=uint32_t(std::round(seen*1000));
        h.chain=lroundf(1e6f*model.moving(120,seen));
        h.prior=lroundf(1e6f*model.moving(600,seen));
    }
#endif
    forecasts.record(rideMedia,h,e);
}
uint32_t logGpsAt=0,logRfAt=0;int lastLogQuality=-9;
int16_t speed10(float v){return std::isfinite(v) && v>=0?int16_t(std::min(32767L,lroundf(v*10))):-1;}
badge::FlightRow flightBase(uint32_t now,uint8_t kind,uint32_t tod=UINT32_MAX){badge::FlightRow r;r.boot=bootId;r.ms=now;r.kind=kind;r.view=uint8_t(view);r.line=regions.active();
    auto k=trip.displayTrain();r.run=k.run<0?65535:k.run;r.date=k.date;r.candidates=trip.service.candidates;r.station=trip.place.id;
    r.flags=(trip.selected.run>=0?1:0)|(trip.service.confirmed?2:0)|(seat.atStation()?8:0);
    if(europeanTimes() && (kind==1 || kind==2 || kind==4 || kind==11 || kind==18 || kind==badge::FlightRow::AssistDecision || kind==badge::RideCheckpoint::Pose)){
        auto& j=*cardRide;auto& m=j.choice.match.at;
        bool selected=j.page.n && j.page.table<8 && (j.manual || j.page.total==1);
        // The planet table has more than 65535 runs. Keep its full key
        // in the station word of these records, including platform waits.
        r.line=selected?-3-int(j.page.table):-1;r.station=selected?m.key.run:0;
        r.run=selected?uint16_t(m.key.run):65535;r.date=selected?m.key.day:0;
        r.candidates=std::min(j.page.total,65535u);r.flags=j.manual?1:selected?2:0;
    }
    auto rf=sky.sample(kind==1?nmea.radioAt(now,tod):now);r.quality=rf.quality;r.groups=rf.systems;r.listed=rf.listed<0?255:rf.listed;r.signal=rf.signal;r.good=rf.over25;r.used=rf.used;r.fourth=rf.fourth;
    if(kind==2)r.tod=rf.split();
    return r;}
void flightAdd(badge::FlightRow r){if(!rideMedia.add(r))Serial.printf("RIDELOG stopped rows=%u\n",flight.next);}
void flightEvent(uint32_t now,uint8_t kind,uint8_t flags=0){if(!rideMedia.room() || replay.active())return;auto r=flightBase(now,kind);
    r.flags|=flags;
    if(gpsClock.known)r.utc=uint32_t(time(nullptr));
    if(kind==4 && (r.flags&1)){
        auto& ride=timedPath()?cardRide->passage.active().trip:trip;
        if(europeanTimes() && cardRide->manual && sdTerrain.timetableId()){
            r.tod=cardRide->choice.match.at.seq;
            // Bind the file-local service key to this timetable edition.
            auto id=ridebook::record_crc((const uint8_t*)sdTerrain.timetableId(),64);
            r.course=int16_t(id>>16);r.spread=uint16_t(id);
        }
        if(ride.fromCall() && ride.hint.observed && r.utc>=ride.hint.observed){
            r.flags|=16;r.chain=int(ride.hint.relation);r.delay=ride.hint.lag;
            r.age=1000u*(r.utc-ride.hint.observed);
            r.x=ride.hint.call;r.y=ride.hint.delay.lo;r.prior=ride.hint.delay.hi;
            r.speed=ride.hint.delay.centre;r.planned=lroundf(32767*ride.hint.delay.left);
        }
    }
    if(kind==3){auto desc=esp_ota_get_app_description();if(desc){memcpy(&r.x,desc->app_elf_sha256,4);memcpy(&r.y,desc->app_elf_sha256+4,4);}}
    flightAdd(r);}
badge::FlightEnergy verifyReturn;
void flightVerify(const badge::NavFix& fix,uint32_t now,field::V raw){
    if(replay.active() || lowPower || verifyReturn.pending || !rideMedia.room(2,badge::RawFlight::Reserve) ||
       (cardRide && cardRide->connection.active))return;
    auto b=timedPath()?&cardRide->passage.active():nullptr;
    auto& ride=b?b->trip:trip;auto& fixOrigin=b?b->anchor:anchor;
    if(hasFix?(now-lastFix<10000 || int32_t(now-lastFix)<0):!ride.fromCall())return;
    uint32_t begin=micros();
    auto r=flightBase(now,18);
    r.age=hasFix?now-lastFix:UINT32_MAX;r.utc=fix.unixSeconds;
    // A buffered epoch can predate a terrain update or a rider input.
    // Count such returns as unavailable. Future evidence would leak in.
    bool later=(ride.joint.at && int32_t(now-ride.joint.at)<0) ||
        (ride.fromCall() && int32_t(now-ride.hint.at)<0) ||
        (fixOrigin.fix.utc && int32_t(now-fixOrigin.at)<=0);
    verifyReturn.start(r,later?MapEstimate{}:positionAt(now),raw,fix.sigma,[&](float s){
        return linePose(r.line,s,1,0,field::Coasting).p;
    });
    verifyReturn.row.tod=micros()-begin;
}
void flightVerifyTick(){
    if(!verifyReturn.pending)return;
    auto begin=micros();
    do{
        if(verifyReturn.step()){
            verifyReturn.row.tod+=micros()-begin;
            if(rideMedia.room(1,badge::RawFlight::Reserve))flightAdd(verifyReturn.row);
            return;
        }
    }while(micros()-begin<1200);
    verifyReturn.row.tod+=micros()-begin;
}
void flightFix(const badge::RideReading& obs){
    bool checking=trip.meter.checking_departure(obs.kmh);
    if(!rideMedia.room() || replay.active())return;
    if(!obs.fromPhone && logGpsAt && obs.tick-logGpsAt<2500 && !checking &&
       !rxProbe.survey.wantReference(obs.tick) && !(sdOnly && rideMedia.detailed()))return;
    if(!obs.fromPhone)logGpsAt=obs.tick;
    auto r=flightBase(obs.tick,1,obs.tod);if(!europeanTimes())r.line=obs.line;r.utc=obs.utc;r.tod=obs.tod;r.x=lroundf(obs.raw.x);r.y=lroundf(obs.raw.y);
    r.speed=speed10(obs.kmh/3.6f);r.sigma=std::clamp(int(lroundf(obs.sigma)),0,255);if(field::norm(obs.course)>.8f)r.course=(int(lroundf(atan2f(obs.course.x,obs.course.y)*180/PI))+360)%360;
    if(obs.loc.s>=0)r.chain=lroundf(obs.loc.s);if(obs.aligned)r.flags|=16;if(checking)r.flags|=32;if(obs.fromPhone)r.flags|=64;
    if(cardRide && cardRide->connection.active)r.flags|=128;
    r.motionQuality(obs.uncertainty);
    // Forecast against the ride evidence BEFORE this receiver epoch enters the recorder.
    if(obs.line==regions.active() && anchor.fix.utc){auto e=railFusion.at(timetable,trip,anchor,obs.tick);if(e.point.ok){
        r.prior=lroundf(e.point.chain);r.predicted=speed10(e.point.speed);r.planned=speed10(e.point.scheduleMps);r.age=obs.tick-anchor.at;
        r.delay=std::clamp(e.point.delay,-32767,32767);r.spread=std::clamp(long(lroundf(e.positionSpread)),0L,65534L);}}
    flightAdd(r);}
// Preserve only the prior coordinate. The next query reuses its CDF buffer.
struct RadioOrigin {float chain=0;int dir=0;const ridebook::RailPortals* axis=nullptr;int line=0;};
badge::FlightRow poseRecord(uint32_t now,uint8_t kind,uint32_t round,const RadioOrigin* before=nullptr){
    auto r=flightBase(now,kind);if(kind==11 || kind==badge::RideCheckpoint::Pose)r.tod=round;
    if(gpsClock.known)r.utc=uint32_t(time(nullptr));auto e=positionAt(now);
    if(e.visible()){r.x=lroundf(e.pose.p.x);r.y=lroundf(e.pose.p.y);r.predicted=speed10(e.pose.v);if(e.loc.s>=0)r.prior=lroundf(e.loc.s);}
    if(e.train.point.ok){r.flags|=32;r.planned=speed10(e.train.point.scheduleMps);r.spread=std::clamp(lroundf(e.train.positionSpread),0L,65534L);r.delay=std::clamp(e.train.point.delay,-32767,32767);}
    if(e.speedKnown)r.flags|=64;if(e.train.point.platform)r.flags|=128;
    if(before){
        r.flags|=4;
        auto& f=e.train.point;
        if(before->axis && before->axis==e.axes.cover[0] && before->line==e.axes.line &&
           before->dir && before->dir==f.dir && e.visible() && f.ok){
            r.chain=lroundf((f.chain-before->chain)*f.dir);r.flags|=16;
        }
    }
    r.age=hasFix?now-lastFix:UINT32_MAX;return r;
}
void flightPose(uint32_t now,uint8_t kind,uint32_t round,const RadioOrigin* before=nullptr){
    flightAdd(poseRecord(now,kind,round,before));
}
void flightRF(uint32_t now,int quality,const RadioOrigin* accepted){
    if(!rideMedia.room() || replay.active())return;
    // Preserve calibration-only surveys alongside a fix as replay input.
    bool trained=cardRide && cardRide->radio.surface().at==now && cardRide->radio.surface().looks>0;
    if(quality==lastLogQuality && now-logRfAt<10000 &&
       !((accepted || trained) && rideMedia.room(1,decltype(rideMedia)::FlashSpare)))return;
    logRfAt=now;lastLogQuality=quality;flightPose(now,2,UINT32_MAX,accepted);
}
unsigned flightRaw(uint32_t now,uint32_t round,badge::CasicSample::Part part,const uint8_t* p,unsigned n){
    if(!ready || replay.active() || lowPower || !rail || bench.phase!=badge::Bench::Idle || !rideMedia.room())return 0;
    static uint32_t previous=0;static bool recorded=false;
    if(!recorded || previous!=round){if(!badge::RawFlight::room(rideMedia))return 0;
        flightPose(now,11,round);previous=round;recorded=true;}
    unsigned slots=badge::RawFlight::append(rideMedia,bootId,now,round,part,p,n);
    Serial.printf("RXRAW round=%lu ms=%lu part=%s bytes=%u slots=%u\n",(unsigned long)round,(unsigned long)now,badge::CasicSample::name(part),n,slots);
    return slots;
}
// Type 9 has a separate payload. Receiver diagnostics never enter the navigation filter.
void flightNav(uint32_t now,const badge::CasicSample& s,bool ack){
    const char* results[]={"ok","timeout","nack","layout"};
    Serial.printf("RXNAV ms=%lu part=%s result=%s ack=%d bytes=%u rx_ms=%lu values=%ld,%ld,%ld,%ld,%d,%d\n",
        (unsigned long)now,badge::CasicSample::name(s.part),results[s.result],ack,s.size,(unsigned long)s.clock,(long)s.a,(long)s.b,(long)s.c,(long)s.d,s.e,s.f);
    if(!rideMedia.room())return;
    auto r=flightBase(now,9);if(gpsClock.known)r.utc=uint32_t(time(nullptr));
    r.flags=s.part|(s.result<<4)|(ack?128:0);r.station=rxProbe.survey.roundId();r.sigma=1;r.tod=s.clock;r.age=s.size;r.x=s.a;r.y=s.b;
    r.chain=s.c;r.prior=s.d;r.speed=s.e;r.planned=s.f;flightAdd(r);
}
void flightChoices(uint32_t now,bool joint){
    if(!rideMedia.room() || replay.active())return;
    static uint32_t last[2]={},signature[2]={};unsigned n=std::min(3u,joint?picker.list.total:trip.coast.n);if(!n)return;
    uint32_t sig=0;for(unsigned i=0;i<n;++i){auto row=joint?picker.row(i):nullptr;auto k=row?row->train.key:trip.coast.keys[i];int line=row?row->train.line:regions.active();sig=sig*16777619u+uint32_t(k.run+1)+uint32_t(line+1)*65536u+k.date;}
    if(last[joint] && now-last[joint]<(sig==signature[joint]?60000u:12000u))return;
    last[joint]=now;signature[joint]=sig;
    for(unsigned i=0;i<n && rideMedia.room();++i){auto row=joint?picker.row(i):nullptr;auto k=row?row->train.key:trip.coast.keys[i];
        auto r=flightBase(now,joint?8:7);r.utc=trip.pickerPosition(now).utc;r.run=k.run;r.date=k.date;r.line=row?row->train.line:regions.active();r.x=i;r.y=row?row->rank:trip.coast.rank[i];
        r.candidates=joint?picker.list.total:trip.service.candidates;flightAdd(r);}}
void flightStation(uint32_t now,unsigned before,uint32_t lastUtc){if(!rideMedia.room() || replay.active())return;
    for(unsigned i=0;i<trip.events.n;++i){auto e=trip.events.items[i];if(before && e.utc<=lastUtc)continue;
        auto r=flightBase(now,6);r.utc=e.utc;r.station=e.station;if(e.departure)r.flags|=16;if(e.presenceOnly)r.flags|=32;flightAdd(r);}}
void flightStatus(bool arm){bool ok=arm?flight.arm():flight.resume();bool blank=!ok && flight.io.safe() && flight.blank(0,flight.Size);
    Serial.printf("RIDELOG state=%s rows=%u capacity=%u data_offset=0x%lx\n",ok?flight.next==flight.Capacity?"full":"recording":blank?"erased-disabled":"occupied-or-ineligible",flight.next,flight.Capacity,(unsigned long)(0x650000+flight.Data));
    rideMedia.permit(ok);flightCardStatus();if(arm && ok)flightEvent(millis(),3);
    if(sdOnly && ok && arm)startRouteAudit();
    if(sdOnly)Serial.printf("ROUTELOG enabled=%d queries=%u windows=%u changes=%u rows=%u pending=%u peak=%u lost=%u discarded=%u budget=%u resident=%u dual=%u pace_pct=%u\n",
        liveAudit!=nullptr,routeAudit.queries,routeAudit.loads,routeAudit.changes,routeAudit.serial,
        routeAudit.pending,routeAudit.peak,routeAudit.lost,rideMedia.discardedAudit,
        cardRide?cardRide->passage.serviceBudget():0,cardRide?cardRide->passage.branches():0,
        unsigned(cardRide && cardRide->passage.dispatch),
        cardRide?unsigned(cardRide->passage.branchNoise().pace.fraction*100+.5f):0);
    if(sdOnly)Serial.printf("FORECAST queued=%u empty=%u partial=%u invalid=%u busy=%u discarded=%u pressure=%u unavailable=%u deferred=%u peak=%u\n",
        forecasts.saved,forecasts.empty,forecasts.partial,forecasts.invalid,forecasts.busy,rideMedia.discardedForecasts,
        forecasts.pressure,forecasts.unavailable,rideMedia.deferred,rideMedia.peak);
    if(ok && flight.next){badge::FlightRow r;bool valid=flight.io.read(flight.Data+(flight.next-1)*sizeof(r),&r,sizeof(r)) &&
        r.tag==0x31474c52 && r.crc==ridebook::record_crc((uint8_t*)&r,sizeof(r)-4);
        Serial.printf("RIDELOG readback index=%u crc=%s kind=%u\n",flight.next-1,valid?"ok":"damaged",valid?r.kind:0);}}
