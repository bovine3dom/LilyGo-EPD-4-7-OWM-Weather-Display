// SPDX-License-Identifier: GPL-3.0-only
// Stationary USB experiment. No UART pass-through or configuration saves.
// The generated header contains one time-limited, public set of broadcast orbits.
#include "../.pio/bench_eph.h"
void acquisitionBench(){
    char arm[4];uint32_t t=millis();unsigned n=0;
    while(n<4 && millis()-t<250){
        if(Serial.available())arm[n++]=char(Serial.read());else delay(1);
    }
    if(n!=4 || memcmp(arm,"fix",3) || arm[3]<'1' || arm[3]>'4')return;
    if(view!=View::Rail || testOwns || replay.active() || lowPower || tripped || !rail || receiverBusy() ||
       bench.phase!=badge::Bench::Idle || badge::phone::radio::active || !gpsClock.known || !sawCentre ||
       h752::supply(battery)!=h752::Supply::Usb || !rxLink.verified || !nmea.measuredGga || nmea.used<4 ||
       millis()-lastFix>1600 || rxProbe.family!=badge::ReceiverProbe::Casic || baud!=badge::ReceiverLink::Fast){
        Serial.println("RXSTART busy");return;
    }
    unsigned mode=arm[3]-'0';
    using Frame=badge::ReceiverAid::Frame;
    static_assert(sizeof(benchEph)==32*sizeof(Frame));
    auto now=time(nullptr);
    Frame src[32];
    if(mode==2){
        if(!assist::aid || !assist::aid->stream.nav.forecast.covers(now))return;
        memcpy(src,assist::aid->stream.nav.forecast.records,sizeof src);
    }else if(mode==3)memcpy(src,benchEph,sizeof src);
    if(mode==2 || mode==3)for(unsigned i=0;i<32;++i){
        if(!src[i].intact() || src[i].sv()!=i+1 || llabs(src[i].reference(now)-now)>7200){
            Serial.println("RXSTART bad or expired data");return;
        }
    }
    badge::ReceiverAid::Hint hint{badge::card::RailChart::latitude(receiverCentre),
                                  badge::card::RailChart::longitude(receiverCentre),std::max(100.f,lastRadius)};
    double height=nmea.height.measured(millis());
    if(mode==4){
        sleepNow(true,false,false,AcquisitionNapSeconds);
        if(!rail || h752::supply(battery)!=h752::Supply::Usb)return;
    }
    // PCAS10,2: cold restart. PCAS10,0: hot restart. Both keep user settings.
    rideEpochs.finish(recordRide);radioTrack.interrupt();batch={};nmea={};sky={};lastRxQuality=-1;
    auto& ack=rxProbe.assistance;ack={};
    uint32_t start=millis(),power=mode==4?receiverAid.powered:start;
    // The restart keeps 115200 baud. Give the first new NMEA sentence its
    // own discovery interval instead of timing it from the previous boot.
    baudAt=start;rxLink.changed();rxWindow.reset(rxCounts());
    receiverAid={};receiverAid.powered=start;skipStartupAid=true;
    Serial.printf("RXSTART mode=%u ms=%u power_ms=%u\n",mode,start,power);
    Serial1.print(mode==4?"$PCAS10,0*1C\r\n":"$PCAS10,2*1E\r\n");Serial1.flush(true);
    if(mode==4 || mode==1)return;
    auto pump=[](unsigned wait){
        uint32_t begin=millis();
        do{drainReceiver(millis());delay(2);}while(millis()-begin<wait);
    };
    while((!nmea.gga || nmea.quality!=0) && millis()-start<5500){
        pump(5);receiverRate(millis());
    }
    if(!nmea.gga || nmea.quality!=0){Serial.println("RXSTART unconfirmed");return;}
    uint32_t lost=millis();pump(1000);
    uint8_t ini[66];
    if(nmea.measuredGga || !badge::ReceiverAid::initial(ini,badge::clockUs()/1000,hint))return;
    if(std::isfinite(height)){memcpy(ini+22,&height,8);badge::ReceiverAid::seal(ini,56,11,1);}
    Serial1.write(ini,sizeof ini);pump(300);
    for(auto& f:src){
        if(nmea.measuredGga)break;
        ack.sending(f.sv());Serial1.write(f.bytes,sizeof f.bytes);pump(baud==9600?100:25);
    }
    pump(350);
    Serial.printf("RXSTART mode=%u loss_ms=%u end_ms=%u baud=%d init_ack=%u eph_ack=%u nak=%u\n",
                  mode,lost,unsigned(millis()),baud,ack.init,ack.records,ack.rejected);
}
