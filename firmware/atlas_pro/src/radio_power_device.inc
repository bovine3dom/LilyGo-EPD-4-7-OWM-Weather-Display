// SPDX-License-Identifier: GPL-3.0-only
// Use the same electrical state in BOOT sleep, Endurance and the awake
// supply comparison. The UART and the shared SPI bus both reach the radio rail.
void releaseRadioPins(){
    Serial1.end();pinMode(43,INPUT);pinMode(44,INPUT);
    btst::Peripherals::releasePins();
}
bool canParkCard(){
    return sdTerrain.closed() && rideMedia.synced && !rideMedia.pending && !rideMedia.errors;
}
void parkRadioPins(){
    releaseRadioPins();
    if(rail || !canParkCard())return;
    // The SD card has a permanent supply. Deselect it before holding its
    // two inputs low. MISO stays an input on the ESP32 and SX1262 side.
    digitalWrite(12,HIGH);pinMode(12,OUTPUT);
    digitalWrite(14,LOW);pinMode(14,OUTPUT);
    digitalWrite(13,LOW);pinMode(13,OUTPUT);
}
void openRadioPort(){
    btst::Peripherals::deselect();
    pinMode(13,INPUT);pinMode(14,INPUT);
    Serial1.setRxBufferSize(4096);Serial1.begin(baud,SERIAL_8N1,44,43);baudAt=millis();
}
void benchTransition(badge::Bench::Phase old){
    using Bench=badge::Bench;
    if(bench.phase==old)return;
    if(bench.phase==Bench::Off){
        rideEpochs.finish(recordRide);
        if(gpsPower(false)){
            parkRadioPins();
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
