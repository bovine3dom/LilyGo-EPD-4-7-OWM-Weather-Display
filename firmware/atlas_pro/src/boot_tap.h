// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
namespace badge {
// Act once on a debounced release. Ignore a BOOT press already held during wake.
class BootTap {
    bool raw=false,stable=false,armed=false;uint32_t since=0;
public:
    void begin(bool down,uint32_t now){raw=stable=down;armed=false;since=now;}
    bool sample(bool down,uint32_t now){
        if(raw!=down){raw=down;since=now;}
        if(raw==stable || now-since<24)return false;
        stable=raw;if(stable){armed=true;return false;}
        bool tap=armed;armed=false;return tap;
    }
};
}
