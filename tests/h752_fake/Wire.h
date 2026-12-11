// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <array>
#include <cassert>
#include <cstdint>

struct TestWire {
    std::array<uint8_t,256> charger{},gauge{};
    uint8_t addr=0,reg=0,value=0,size=0; bool missing=false;
    void beginTransmission(uint8_t a){ addr=a;size=0; }
    void write(uint8_t b){ if(size++==0)reg=b;else value=b; }
    auto& regs(){ assert(addr==0x6b || addr==0x55);return addr==0x6b?charger:gauge; }
    int endTransmission(bool=true){
        if(missing)return 2;
        if(size==2)regs()[reg]=value;
        return 0;
    }
    int requestFrom(uint8_t a,uint8_t n){ assert(a==addr);return missing?0:n; }
    int read(){ return regs()[reg++]; }
};
inline TestWire Wire;
