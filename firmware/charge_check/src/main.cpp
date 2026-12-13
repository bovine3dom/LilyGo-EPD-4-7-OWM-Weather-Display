// SPDX-License-Identifier: GPL-3.0-only
#ifdef H752_CHARGE_MONITOR
#include <Wire.h>
#include "../../common/h752_charge.h"
using namespace h752;
namespace { Sample initial; bool safetyTrip=false; }
void setup(){
    Serial.begin(115200);pinMode(11,OUTPUT);digitalWrite(11,LOW); // front light off
    Wire.begin(39,40,100000);Wire.setTimeOut(40);delay(50);
    initial=sample();print("initial",initial);
    if(initial.valid() && initial.adc>=0)updateReg(Charger,2,0x40,0x40); // continuous ADC, measurement only
    if(readReg(Expander,0)>=0 && updateReg(Expander,2,1,0))updateReg(Expander,6,1,0); // GPS/LoRa supply off
    if(initial.valid() && ((initial.latched|initial.fault)&0x38))safetyTrip=true;
    setCpuFrequencyMhz(80);
}
void loop(){
    static int n=0;if(n==2 || n==5) print("initial-copy",initial);
    Sample s=sample();const char* action=policy(s,safetyTrip);print(action,s);++n;delay(3000);
}
#endif
