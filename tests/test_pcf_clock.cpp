// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/pcf_clock.h"
#include <cassert>
int main(){
    badge::PcfClock p;
    assert(!p.utc() && !p.encode(0) && !p.encode(2147483648LL));
    for(int64_t t=1577836800;t<=INT32_MAX;t+=43691)assert(p.encode(t) && p.utc()==t);
    assert(p.encode(1709164800) && p.reg[5]==0x29 && p.reg[7]==2 && p.reg[8]==0x24);
    p.reg[8]=0x25;assert(!p.utc());
    for(unsigned i:{0,2,3,4,5,6,7,8}){
        assert(p.encode(1797251400));
        p.reg[i]=i==0?0x20:0xff;assert(!p.utc());
    }
    p.encode(1797251400);p.reg[2]=0x80;assert(!p.utc());
    p.reg[2]=0x1a;assert(!p.utc());
    p.reg[2]=0;p.reg[7]|=0x80;assert(!p.utc());
}
