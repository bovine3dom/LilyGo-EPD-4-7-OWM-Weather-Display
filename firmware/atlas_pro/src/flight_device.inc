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
badge::FlightLog<FlightIO> flight;uint32_t logGpsAt=0,logRfAt=0;int lastLogQuality=-9;
int16_t speed10(float v){return std::isfinite(v) && v>=0?int16_t(std::min(32767L,lroundf(v*10))):-1;}
badge::FlightRow flightBase(uint32_t now,uint8_t kind){badge::FlightRow r;r.boot=bootId;r.ms=now;r.kind=kind;r.view=uint8_t(view);r.line=regions.active();
    auto k=trip.displayTrain();r.run=k.run<0?65535:k.run;r.date=k.date;r.candidates=trip.service.candidates;r.station=trip.place.id;
    r.flags=(trip.selected.run>=0?1:0)|(trip.service.confirmed?2:0)|(riderBetweenTables()?4:0)|(seat.atStation()?8:0);
    auto rf=sky.sample(now);r.quality=rf.quality;r.groups=rf.systems;r.listed=rf.listed<0?255:rf.listed;r.signal=rf.signal;r.good=rf.over25;r.used=rf.used;r.fourth=rf.fourth;
    return r;}
void flightAdd(badge::FlightRow r){if(!flight.add(r))Serial.printf("RIDELOG stopped rows=%u\n",flight.next);}
void flightEvent(uint32_t now,uint8_t kind){if(!flight.enabled || flight.next>=flight.Capacity || replay.active())return;auto r=flightBase(now,kind);
    if(gpsClock.known)r.utc=uint32_t(time(nullptr));
    if(kind==3){auto desc=esp_ota_get_app_description();if(desc){memcpy(&r.x,desc->app_elf_sha256,4);memcpy(&r.y,desc->app_elf_sha256+4,4);}}
    flightAdd(r);}
void flightFix(const badge::RideReading& obs){if(!flight.enabled || flight.next>=flight.Capacity || replay.active() || (logGpsAt && obs.tick-logGpsAt<2500))return;
    logGpsAt=obs.tick;auto r=flightBase(obs.tick,1);r.line=obs.line;r.utc=obs.utc;r.tod=obs.tod;r.x=lroundf(obs.raw.x);r.y=lroundf(obs.raw.y);
    r.speed=speed10(obs.kmh/3.6f);r.sigma=std::clamp(int(lroundf(obs.sigma)),0,255);if(field::norm(obs.course)>.8f)r.course=(int(lroundf(atan2f(obs.course.x,obs.course.y)*180/PI))+360)%360;
    if(obs.loc.s>=0)r.chain=lroundf(obs.loc.s);if(obs.aligned)r.flags|=16;
    // Forecast against the ride evidence BEFORE this receiver epoch enters the recorder.
    if(obs.line==regions.active() && !riderBetweenTables() && anchor.fix.utc){auto e=railFusion.at(timetable,trip,anchor,obs.tick);if(e.point.ok){
        r.prior=lroundf(e.point.chain);r.predicted=speed10(e.point.speed);r.planned=speed10(e.point.scheduleMps);r.age=obs.tick-anchor.at;
        r.delay=std::clamp(e.point.delay,-32767,32767);r.spread=std::clamp(long(lroundf(e.positionSpread)),0L,65534L);}}
    flightAdd(r);}
void flightRF(uint32_t now,int quality){if(!flight.enabled || flight.next>=flight.Capacity || replay.active() || (quality==lastLogQuality && now-logRfAt<10000))return;
    logRfAt=now;lastLogQuality=quality;auto r=flightBase(now,2);if(gpsClock.known)r.utc=uint32_t(time(nullptr));auto e=positionAt(now);
    if(e.visible){r.x=lroundf(e.pose.p.x);r.y=lroundf(e.pose.p.y);r.predicted=speed10(e.pose.v);if(e.loc.s>=0)r.prior=lroundf(e.loc.s);}
    r.age=hasFix?now-lastFix:UINT32_MAX;flightAdd(r);}
void flightStatus(bool arm){bool ok=arm?flight.arm():flight.resume();bool blank=!ok && flight.io.safe() && flight.blank(0,flight.Size);
    Serial.printf("RIDELOG state=%s rows=%u capacity=%u data_offset=0x%lx\n",ok?flight.next==flight.Capacity?"full":"recording":blank?"erased-disabled":"occupied-or-ineligible",flight.next,flight.Capacity,(unsigned long)(0x650000+flight.Data));
    if(arm && ok)flightEvent(millis(),3);
    if(ok && flight.next){badge::FlightRow r;bool valid=flight.io.read(flight.Data+(flight.next-1)*sizeof(r),&r,sizeof(r)) &&
        r.tag==0x31474c52 && r.crc==ridebook::record_crc((uint8_t*)&r,sizeof(r)-4);
        Serial.printf("RIDELOG readback index=%u crc=%s kind=%u\n",flight.next-1,valid?"ok":"damaged",valid?r.kind:0);}}
