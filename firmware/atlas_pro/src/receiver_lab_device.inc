// SPDX-License-Identifier: GPL-3.0-only
// Included by the GNSS diagnostic build. Raw payloads stay in the local USB and badge logs.
bool labCookie(uint32_t value){Preferences p;if(!p.begin("gnss-lab",false))return false;
    bool ok=p.putUInt("restore",value)==sizeof(value);p.end();return ok;}
void labEvent(const badge::ReceiverLab& l,const char* event){
    Serial.printf("RXLAB ms=%lu round=%lu stage=%s event=%s gg=%u fixed=%u usb=%d try=%u dirty=%d done=%d ack=%u nak=%u table=%u rates=%d,%d,%d,%d ctrl=%u ranges=%u valid_pr=%u geom=%u crc=%u partial=%u layout=%u\n",
        (unsigned long)millis(),(unsigned long)l.round,l.state(),event,l.seen(),l.fixes(),h752::supply(battery)==h752::Supply::Usb,l.count(),l.restoring(),l.complete(),l.ackCount(),l.nackCount(),l.entries(),
        l.tableRate(0x4e,3),l.tableRate(1,0x20),l.tableRate(3,0x10),l.tableRate(3,0x11),l.controls(),l.ranges(),l.validRanges(),l.positions(),l.checksumErrors,l.partialFrames,l.badSizes);
    if(!strcmp(l.state(),"nav-pair") && (!strcmp(event,"end") || !strcmp(event,"same-tick")))
        Serial.printf("RXPAIR round=%lu sys=%s parts=%u same_tick=%u rx_ms=%lu sol=%u used=%u clock_flags=%u valid_ch=%u orbit_ch=%u\n",
            (unsigned long)l.round,l.glonass()?"glo":"gps",l.pairParts(),l.sameTick(),(unsigned long)l.pairTime(),l.posValid,l.solUsed,l.clockFlags,l.channelValid,l.channelOrbits);
}
void labData(uint32_t now,uint32_t round,badge::CasicSample::Part part,const uint8_t* src,unsigned n){
    flightRaw(now,round,part,src,n);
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
    if(rxProbe.family==badge::ReceiverProbe::Unidentified && nmea.good && now-nmea.lastGood<3000 && (!rxProbe.tried || now-lastPoll>=15000)){
        lastPoll=now;rxProbe.poll(labSend);}
    if(rxProbe.family==badge::ReceiverProbe::Casic)rangeLab.tick(now,h752::supply(battery)==h752::Supply::Usb,labSend);
}
