// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cassert>
#include <cstdio>
#include <cstring>
constexpr int OUTPUT=1,HIGH=1;
struct MockSPI {
    bool active=false;
    void begin(int,int,int){assert(!active);active=true;}
    void end(){assert(active);active=false;}
};
inline MockSPI SPI;
inline void delay(unsigned){assert(!SPI.active);}
inline void digitalWrite(int,int){}
inline void pinMode(int,int){}
