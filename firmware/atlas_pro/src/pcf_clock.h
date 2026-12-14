// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/regular_week.hpp"
#include "badge_clock.h"

namespace badge {
// PCF8563 registers 00h..08h, read as one burst. Keep the calendar in UTC.
// Bit 7 in seconds means the oscillator supply fell below its safe limit.
struct PcfClock {
    uint8_t reg[9]{};
    static uint8_t bcd(unsigned v){return uint8_t(v%10+16*(v/10));}
    static int value(unsigned v){return (v&15)>9?-1:int(v/16*10+v%16);}
    static bool valid(int64_t t){return t>=1577836800 && t<=INT32_MAX;}
    bool encode(int64_t t){
        if(!valid(t))return false;
        int days=t/86400;auto date=ridebook::civil(days);
        reg[2]=bcd(t%60);reg[3]=bcd(t/60%60);reg[4]=bcd(t/3600%24);
        reg[5]=bcd(date.d);reg[6]=(days+4)%7;reg[7]=bcd(date.m);reg[8]=bcd(date.y-2000);
        return true;
    }
    int64_t utc()const{
        if((reg[0]&0xa8) || (reg[2]&0x80) || (reg[7]&0x80))return 0;
        int s=value(reg[2]),m=value(reg[3]&127),h=value(reg[4]&63),day=value(reg[5]&63),
            month=value(reg[7]&31),y=value(reg[8])+2000;
        if(s<0 || s>59 || m<0 || m>59 || h<0 || h>23 || month<1 || month>12 || day<1 || day>31 || y<2020)return 0;
        int days=ridebook::ordinal(y,month,day);
        if(ridebook::civil(days).d!=day || (days+4)%7!=(reg[6]&7))return 0;
        int64_t t=days*86400LL+h*3600+m*60+s;
        return valid(t)?t:0;
    }
};
}
