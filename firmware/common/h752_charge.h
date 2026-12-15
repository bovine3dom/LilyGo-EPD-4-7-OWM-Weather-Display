// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>
#include <esp32-hal-i2c.h>
#include <algorithm>
#include "battery_eta.h"

namespace h752 {
constexpr uint8_t Charger=0x6b,Gauge=0x55,Expander=0x20;
inline int readReg(uint8_t addr,uint8_t reg,uint8_t size=1) {
    // The paint task owns Wire's transaction state and RX cursor. Use
    // the same bus lock as touch, with a private buffer through the read.
    uint8_t bytes[2]{};size_t got=0;
    if(!size || size>sizeof(bytes) ||
       i2cWriteReadNonStop(0,addr,&reg,1,bytes,size,40,&got)!=ESP_OK || got!=size)return -1;
    return bytes[0]|(int(bytes[1])<<8);
}
inline bool writeReg(uint8_t addr,uint8_t reg,uint8_t value) {
    const uint8_t cmd[]={reg,value};
    return i2cWrite(0,addr,cmd,sizeof(cmd),40)==ESP_OK;
}
inline bool updateReg(uint8_t addr,uint8_t reg,uint8_t mask,uint8_t bits) {
    int was=readReg(addr,reg);if(was<0)return false;
    uint8_t next=(was&~mask)|(bits&mask);if(next==was)return true;
    if(!writeReg(addr,reg,next))return false;
    int got=readReg(addr,reg);return got>=0 && (got&mask)==(next&mask);
}
struct Sample {
    int id,input,adc,ctrl,rate,pre,target,timer,batfet,status,latched,fault,batadc,vbus,ichg,dpm;
    int mv,ma,avg,soc,temp,battery;
    bool valid() const {return id>=0 && ((id>>3)&7)==0 && input>=0 && ctrl>=0 && rate>=0 &&
        pre>=0 && target>=0 && timer>=0 && batfet>=0 && status>=0 && latched>=0 && fault>=0 && vbus>=0;}
};
inline Sample sample() {
    auto reg=[](int r){return readReg(Charger,r);};auto g=[](int r){return readReg(Gauge,r,2);};
    // REG0C first returns fault history, then present faults. Retain both.
    return {reg(20),reg(0),reg(2),reg(3),reg(4),reg(5),reg(6),reg(7),reg(9),reg(11),reg(12),reg(12),reg(14),reg(17),reg(18),reg(19),
            g(8),g(12),g(20),g(44),g(6),g(10)};
}
enum class Supply {Unknown,Usb,Battery};
inline Supply supply(const Sample& s){
    if(!s.valid() || (s.ctrl&32) || (s.batfet&32))return Supply::Unknown;
    if((s.status&0xfc) || (s.vbus&128))return Supply::Usb;
    // High impedance can hide a connected cable. Require a physical
    // disconnect for the battery switch and reserve policy.
    if(s.input&0x80)return Supply::Unknown;
    if(s.battery<0 || !(s.battery&8) || s.mv<2500 || s.mv>4500 || s.ma<0 || int16_t(s.ma)>0)return Supply::Unknown;
    return Supply::Battery;
}
// Only a healthy, discharging battery can trigger a reserve action.
inline int batteryPercent(const Sample& s){
    return supply(s)==Supply::Battery && !((s.latched|s.fault)&0x7f) &&
        s.soc>=0 && s.soc<=100?s.soc:-1;
}
// A successful BATFET cut can remove I2C power before readback or even the final ACK.
inline bool switchOffBattery(int maxPercent=-1){
    auto s=sample();if(supply(s)!=Supply::Battery)return false;
    if(maxPercent>=0 && (batteryPercent(s)<0 || s.soc>maxPercent))return false;
    return writeReg(Charger,9,uint8_t(s.batfet|0x20));
}
// Read-only standard commands from BQ27220 TRM sections 2.8–2.12. This is separate from charger control.
inline PowerReading powerReading(const Sample& s){
    int phase=s.status<0?-1:(s.status>>3)&3;
    bool ok=s.valid() && s.battery>=0 && (s.battery&8) && s.soc>=0 && s.soc<=100 && s.ma>=0 && s.avg>=0;
    bool pg=ok && (s.status&4) && !(s.ctrl&32) && (s.vbus&128);
    bool safe=s.fault>=0 && !(s.fault&0x7f);
    return {ok,s.soc,int(int16_t(s.ma)),int(int16_t(s.avg)),pg,safe && (s.ctrl&16) && (phase==1 || phase==2),
            safe && phase==3,{readReg(Gauge,0x16,2),readReg(Gauge,0x18,2),readReg(Gauge,0x10,2),readReg(Gauge,0x12,2)}};
}
inline void print(const char* tag,const Sample& s) {
    Serial.printf("CHARGE %s t=%lus id=%02x pg=%d src=%d enable=%d phase=%d hiz=%d otg=%d batfet_off=%d fault=%02x/%02x vbus=%dmV ",
        tag,millis()/1000,s.id,(s.status>>2)&1,s.status>>5,(s.ctrl>>4)&1,(s.status>>3)&3,s.input>>7,(s.ctrl>>5)&1,(s.batfet>>5)&1,
        s.latched,s.fault,(s.vbus&128)?2600+100*(s.vbus&127):0);
    Serial.printf("gauge=%dmV soc=%d%% net=%dmA avg=%dmA temp_dK=%d flags=%04x chip_ibat=%dmA thermal=%d dpm=%02x iin=%dmA ilim_pin=%d ichg=%dmA vreg=%dmV timer=%02x\n",
        s.mv,s.soc,int(int16_t(s.ma)),int(int16_t(s.avg)),s.temp,s.battery,50*(s.ichg&127),(s.batadc>>7)&1,s.dpm,
        100+50*(s.input&63),(s.input>>6)&1,64*(s.rate&127),3840+16*(s.target>>2),s.timer);
}
// BQ27220 BatteryStatus (TRM 2.7): present, with OTC, OTD, CHGINH and TCA clear.
// CHGINH can stay set after the temperature returns inside the start limits.
inline bool gaugeAllowsCharge(int flags){
    return flags>=0 && (flags&8) && !(flags&0x0d40);
}
inline const char* policy(const Sample& s,bool& safetyTrip) {
    if(!s.valid()) return "read-error";
    if((s.latched|s.fault)&0x38) safetyTrip=true; // retain evidence of a charge or battery fault
    // This battery-powered badge is a USB sink. VBUS_GD and PG can both be
    // zero while the IC is sourcing VBUS: clear boost BEFORE testing PG.
    // These limits only decrease existing settings, including during handover.
    if(!updateReg(Charger,0,0x3f,std::min(s.input&63,8)) ||
       !updateReg(Charger,4,0x7f,std::min(s.rate&127,6)) ||
       !updateReg(Charger,6,0xfc,std::min(s.target>>2,22)<<2))return "limit-error";
    if(s.ctrl&32)return updateReg(Charger,3,0x20,0)?"boost-off":"boost-write-error";
    if(s.ma<0 || s.mv<0 || s.temp<0 || s.battery<0)return "gauge-read-error";
    if(safetyTrip || ((s.latched|s.fault)&0x7f))return "hardware-fault";
    if(!(s.status&4) || !(s.vbus&128) || (s.status>>5)==7 || (s.input&128) || (s.batfet&32))return "input-or-power-path";
    if(!gaugeAllowsCharge(s.battery) || s.mv<3000 || s.mv>=4192 || s.temp<2782 || s.temp>3132)return "battery-guard";
    if(((s.status>>3)&3)==3 || !(s.rate&127))return "complete-or-zero-current";
    // Cap legacy settings. Keep any lower hardware/source limit. Preserve TS,
    // precharge, termination, the safety timer, watchdog settings and BATFET.
    if(!updateReg(Charger,3,0x10,0x10))return "write-error";
    // Service an already enabled I2C watchdog; this is separate from the charge safety timer.
    if(s.timer&0x30){int v=readReg(Charger,3);if(v>=0)writeReg(Charger,3,v|64);}
    return "usb-limits";
}
} // namespace h752
