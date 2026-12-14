// SPDX-License-Identifier: GPL-3.0-only
// Included by the GNSS diagnostic build. Raw payloads stay in the local USB and badge logs.
badge::SkySurvey skySurvey;
bool labCookie(uint32_t value){Preferences p;if(!p.begin("gnss-lab",false))return false;
    bool ok=p.putUInt("restore",value)==sizeof(value);p.end();return ok;}
// NVS commits once per verified restoration. The diagnostic remains useful with the USB cable out.
struct LabResult {uint32_t tag,boot,ms,complete,control,ranges,valid,geometry,seen[3],fixed[3],checksum;};
void labSaved(const badge::ReceiverLab* current=nullptr){
    Preferences p;if(!p.begin("gnss-lab",false))return;LabResult r{};const char* key="result1";
    if(current){auto& l=*current;r.tag=0x3158524c;r.boot=bootId;r.ms=millis();r.complete=l.complete();r.control=l.controls();
        r.ranges=l.ranges();r.valid=l.validRanges();r.geometry=l.positions();
        for(int i=0;i<3;i++){r.seen[i]=l.windowGga[i];r.fixed[i]=l.windowFixed[i];}
        r.checksum=ridebook::record_crc((const uint8_t*)&r,offsetof(LabResult,checksum));
        if(p.putBytes(key,&r,sizeof(r))!=sizeof(r)){Serial.println("RXLABSAVE result storage failed");return;}
    }else if(p.getBytesLength(key)!=sizeof(r) || p.getBytes(key,&r,sizeof(r))!=sizeof(r) || r.tag!=0x3158524c ||
             r.checksum!=ridebook::record_crc((const uint8_t*)&r,offsetof(LabResult,checksum)))return;
    Serial.printf("RXLABSAVE boot=%08lx ms=%lu complete=%lu ctrl=%lu ranges=%lu valid_pr=%lu geom=%lu fixed=%lu/%lu,%lu/%lu,%lu/%lu\n",
        (unsigned long)r.boot,(unsigned long)r.ms,(unsigned long)r.complete,(unsigned long)r.control,(unsigned long)r.ranges,
        (unsigned long)r.valid,(unsigned long)r.geometry,(unsigned long)r.fixed[0],(unsigned long)r.seen[0],(unsigned long)r.fixed[1],
        (unsigned long)r.seen[1],(unsigned long)r.fixed[2],(unsigned long)r.seen[2]);
}
void labEvent(const badge::ReceiverLab& l,const char* event){
    if(!strcmp(event,"status"))Serial.printf("RXSKY bearings=%lu updates=%lu compared=%lu within5=%lu breaks=%lu\n",
        (unsigned long)skySurvey.bearings,(unsigned long)skySurvey.updates,(unsigned long)skySurvey.compared,
        (unsigned long)skySurvey.within5,(unsigned long)skySurvey.breaks);
    if(!strcmp(event,"fixed-test-restored") || !strcmp(event,"partial-test-restored"))labSaved(&l);
    else if(!strcmp(event,"status") || !strcmp(event,"armed"))labSaved();
    Serial.printf("RXLAB ms=%lu round=%lu stage=%s event=%s gg=%u fixed=%u usb=%d try=%u dirty=%d done=%d ack=%u nak=%u table=%u rates=%d,%d,%d,%d ctrl=%u ranges=%u valid_pr=%u geom=%u crc=%u partial=%u layout=%u\n",
        (unsigned long)millis(),(unsigned long)l.round,l.state(),event,l.seen(),l.fixes(),h752::supply(battery)==h752::Supply::Usb,l.count(),l.restoring(),l.complete(),l.ackCount(),l.nackCount(),l.entries(),
        l.tableRate(0x4e,3),l.tableRate(1,0x20),l.tableRate(3,0x10),l.tableRate(3,0x11),l.controls(),l.ranges(),l.validRanges(),l.positions(),l.checksumErrors,l.partialFrames,l.badSizes);
    if(!strcmp(l.state(),"nav-pair") && (!strcmp(event,"end") || !strcmp(event,"same-tick")))
        Serial.printf("RXPAIR round=%lu sys=%s parts=%u same_tick=%u rx_ms=%lu sol=%u used=%u clock_flags=%u valid_ch=%u orbit_ch=%u\n",
            (unsigned long)l.round,l.glonass()?"glo":"gps",l.pairParts(),l.sameTick(),(unsigned long)l.pairTime(),l.posValid,l.solUsed,l.clockFlags,l.channelValid,l.channelOrbits);
}
void labData(uint32_t now,uint32_t round,badge::CasicSample::Part part,const uint8_t* src,unsigned n){
    flightRaw(now,round,part,src,n);
    if(part==badge::CasicSample::Sol)skySurvey.solution(now,src,n);
    if(part==badge::CasicSample::Gps)skySurvey.channels(now,src,n);
    if(!Serial || h752::supply(battery)!=h752::Supply::Usb)return;
    // One short line per chunk also survives the framing of the laptop's serial logger.
    for(unsigned off=0;off<n;off+=64){unsigned count=std::min(n-off,64u);char hex[129];constexpr char digits[]="0123456789abcdef";
        for(unsigned i=0;i<count;++i){auto b=src[off+i];hex[2*i]=digits[b>>4];hex[2*i+1]=digits[b&15];}hex[2*count]=0;
        Serial.printf("RXLABDATA boot=%08lx ms=%lu round=%lu part=%s n=%u off=%u hex=%s\n",(unsigned long)bootId,(unsigned long)now,(unsigned long)round,badge::CasicSample::name(part),n,off,hex);}
}
void startReceiverLab(){
    Preferences p;if(p.begin("gnss-lab",false)){rangeLab.resetPending(p.getUInt("restore",0));p.end();rangeLab.cookie=labCookie;}
    rangeLab.event=labEvent;rangeLab.data=labData;rxProbe.lab=&rangeLab;labEvent(rangeLab,"armed");
}
void labTick(uint32_t now){
    if(bench.phase!=badge::Bench::Idle){if(rangeLab.active())interruptReceiverLab(now);return;}
    if(rxProbe.family==badge::ReceiverProbe::Unidentified && rxLink.verified && nmea.good && now-nmea.lastGood<3000 && (!rxProbe.tried || now-lastPoll>=15000)){
        lastPoll=now;rxProbe.poll(labSend);}
    // Discovery also runs in Endurance. Keep its quiet intervals free of diagnostics.
    if(ecoActive)return;
    auto source=h752::supply(battery);
    bool field=source==h752::Supply::Battery && battery.valid() && !tripped && battery.soc>=35 && battery.mv>=3600 && badge::RawFlight::room(rideMedia);
    if(rxProbe.family==badge::ReceiverProbe::Casic)rangeLab.tick(now,source==h752::Supply::Usb,labSend,field,!sdOnly);
}
