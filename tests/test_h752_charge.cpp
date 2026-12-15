// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/common/h752_charge.h"
#include <cassert>
#include <cstring>

using namespace h752;
void word(int reg,unsigned value){ Wire.gauge[reg]=value&255;Wire.gauge[reg+1]=(value>>8)&255; }
void reset(){
    Wire={};
    Wire.charger[20]=6;Wire.charger[0]=63;Wire.charger[3]=0x30;
    Wire.charger[4]=16;Wire.charger[6]=0x5e;Wire.charger[7]=0x8d;Wire.charger[11]=0xe0;
    word(6,3020);word(8,3532);word(10,0x4028);word(12,uint16_t(-93));word(20,uint16_t(-93));word(44,11);
}
void plugged(){ Wire.charger[11]=0x54;Wire.charger[17]=0x98; }
void expect(bool& trip,const char* result){ assert(!std::strcmp(policy(sample(),trip),result)); }
int main(){
    bool trip=false;reset();
    // A paint transaction can remain in progress during an entire sample.
    Wire.beginTransmission(Expander);Wire.write(2);
    assert(int16_t(sample().ma)==-93);
    shortRead=true;assert(readReg(Gauge,12,2)==-1 && !sample().valid());shortRead=false;
    assert(readReg(Gauge,12,0)==-1 && readReg(Gauge,12,3)==-1);
    failWrite=true;expect(trip,"limit-error");assert(Wire.charger[0]==63);failWrite=false;
    expect(trip,"boost-off"); // VBUS_GD and PG are both zero in boost mode.
    assert(Wire.addr==Expander && Wire.reg==2 && Wire.size==1);
    assert(Wire.charger[3]==0x10 && Wire.charger[0]==8);
    assert(Wire.charger[4]==6 && Wire.charger[6]==0x5a && Wire.charger[7]==0x8d);
    Wire.charger[3]=0;expect(trip,"input-or-power-path");assert(Wire.charger[3]==0);
    plugged();
    for(unsigned flags:{0x4020,0x4068,0x4128,0x4428,0x4828}){
        word(10,flags);expect(trip,"battery-guard");assert(Wire.charger[3]==0);
    }
    assert(!gaugeAllowsCharge(-1));
    word(10,0x4028);expect(trip,"usb-limits");assert(Wire.charger[3]==0x10);

    // Keep an existing smaller input/charge limit and the external ILIM pin.
    Wire.charger[0]=0x43;Wire.charger[4]=3;Wire.charger[6]=0x32;
    expect(trip,"usb-limits");assert(Wire.charger[0]==0x43 && Wire.charger[4]==3 && Wire.charger[6]==0x32);

    Wire.charger[3]=0;word(6,3150);expect(trip,"battery-guard");assert(Wire.charger[3]==0);
    word(6,3020);Wire.charger[12]=0x10;expect(trip,"hardware-fault");assert(trip && Wire.charger[3]==0);
    Wire.charger[12]=0;expect(trip,"hardware-fault");assert(Wire.charger[3]==0);
    reset();Wire.missing=true;expect(trip,"read-error");
}
