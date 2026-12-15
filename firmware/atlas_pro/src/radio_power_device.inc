// SPDX-License-Identifier: GPL-3.0-only
// Use the same electrical state in BOOT sleep, Endurance and the awake
// supply comparison. The UART and the shared SPI bus both reach the radio rail.
void releaseRadioPins(){
    Serial1.end();pinMode(43,INPUT);pinMode(44,INPUT);
    btst::Peripherals::releasePins();
}
void openRadioPort(){
    btst::Peripherals::deselect();
    Serial1.setRxBufferSize(4096);Serial1.begin(baud,SERIAL_8N1,44,43);baudAt=millis();
}
void benchTransition(badge::Bench::Phase old){
    using Bench=badge::Bench;
    if(bench.phase==old)return;
    if(bench.phase==Bench::Off){
        rideEpochs.finish(recordRide);
        if(gpsPower(false)){
            releaseRadioPins();
            if(cardRide)cardRide->gap();
            if(trip.started && !trip.inGap)trip.pause(millis());
        }else{
            bench.phase=Bench::Idle;
            Serial.println("BENCH receiver shutdown failed");
            gpsPower(!lowPower);
        }
    }else if(old==Bench::Off){
        // Includes cancellation by USB, a page change, BOOT or the battery guard.
        openRadioPort();
        if(!gpsPower(!lowPower)){
            bench.phase=Bench::Idle;
            Serial.println("BENCH receiver restore failed");
        }
    }
    if(old==Bench::Off || bench.phase==Bench::Off){
        nmea={};batch={};fixTicks={};baudAt=millis();
    }
    Serial.printf("BENCH phase=%d gps=%d\n",int(bench.phase),rail);
}
void stopBench(){auto old=bench.phase;bench.phase=badge::Bench::Idle;benchTransition(old);}
