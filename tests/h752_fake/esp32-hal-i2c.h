// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Wire.h"
#include <cstddef>
constexpr int ESP_OK=0;
inline bool shortRead=false,failWrite=false;
inline int i2cWriteReadNonStop(uint8_t bus,uint16_t addr,const uint8_t* cmd,size_t n,
                               uint8_t* dst,size_t count,uint32_t timeout,size_t* got){
    assert(bus==0 && timeout==40 && n==1 && count>=1 && count<=2);
    assert(addr==0x6b || addr==0x55);
    if(Wire.missing)return -1;
    const auto& regs=addr==0x6b?Wire.charger:Wire.gauge;
    *got=count-shortRead;
    for(size_t i=0;i<*got;i++)dst[i]=regs.at(cmd[0]+i);
    return ESP_OK;
}
inline int i2cWrite(uint8_t bus,uint16_t addr,const uint8_t* cmd,size_t n,uint32_t timeout){
    assert(bus==0 && addr==0x6b && timeout==40 && n==2);
    if(Wire.missing || failWrite)return -1;
    Wire.charger[cmd[0]]=cmd[1];return ESP_OK;
}
