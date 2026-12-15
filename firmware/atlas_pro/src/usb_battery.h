// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../common/h752_charge.h"

namespace badge {
// A diagnostic can isolate the BQ25896 input while the host still sees USB.
// Keep this distinct from physical cable removal for shutdown and reserve.
struct UsbBattery {
    enum Mode : uint8_t {Idle,Menu,Sleep,Compare};
    static constexpr uint8_t HiZ=0x80, Cookie=0xb0;
    using Save=bool (*)(uint8_t);
    Mode mode=Idle;
    uint8_t ticket=0;
    uint32_t started=0;

    static bool healthy(const h752::Sample& s,bool tripped){
        return !tripped && s.valid() && (s.id&0x3f)==6 && !s.latched && !s.fault &&
            (s.ctrl&0x30)==0x10 && !(s.batfet&32) && (s.timer&0x38)==8 &&
            (s.input&63)<=8 && (s.rate&127)<=6 && (s.target>>2)<=22 &&
            s.battery>=0 && (s.battery&8) && !(s.battery&0xc40) &&
            s.temp>=2782 && s.temp<=3132 && s.soc>=30 && s.soc<=100 &&
            s.mv>=3500 && s.mv<4192 && s.ma>=0 && s.avg>=0;
    }
    static bool pending(uint8_t value){return value>=Cookie && value<=Cookie+8;}
    bool begin(unsigned request,const h752::Sample& s,bool tripped,uint32_t now,Save save){
        if(ticket || mode!=Idle || request<Menu || request>Compare || !healthy(s,tripped) ||
           (s.input&HiZ) || !(s.vbus&128) || !(s.status&4) || !(s.status>>5) || (s.status>>5)==7)return false;
        // Save ownership and the input limit before the first I2C write.
        auto mark=uint8_t(Cookie+(s.input&63));
        if(!save(mark))return false;
        ticket=mark;
        // Even a failed readback leaves the caller responsible for restore.
        if(!h752::updateReg(h752::Charger,0,HiZ,HiZ))return false;
        mode=Mode(request);started=now;return true;
    }
    bool isolated(const h752::Sample& s,bool tripped)const{
        return mode!=Idle && healthy(s,tripped) && (s.input&HiZ);
    }
    bool measuring(const h752::Sample& s,bool tripped)const{
        return isolated(s,tripped) && int16_t(s.ma)<0 && int16_t(s.ma)!=INT16_MIN;
    }
    bool expired(uint32_t now)const{
        return mode!=Idle && now-started>=(mode==Compare?300000u:20000u);
    }
    // REG00 only. Source detection can reset IINLIM after REGN starts.
    // Preserve the lower of the new and original limits, including on reset.
    template<class Wait> bool restore(Save save,Wait wait){
        mode=Idle;
        if(!pending(ticket))return !ticket;
        int ctrl=h752::readReg(h752::Charger,3),input=h752::readReg(h752::Charger,0);
        if(ctrl<0 || (ctrl&32) || input<0)return false;
        if(!h752::updateReg(h752::Charger,0,0xbf,std::min(input&63,ticket-Cookie)))return false;
        if(input&HiZ)wait();
        input=h752::readReg(h752::Charger,0);
        if(input<0 || (input&HiZ) ||
           !h752::updateReg(h752::Charger,0,63,std::min(input&63,ticket-Cookie)) || !save(0))return false;
        ticket=0;return true;
    }
};
}
