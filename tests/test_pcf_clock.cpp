// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/pcf_clock.h"
#include <cassert>
#include "../firmware/atlas_pro/src/phone_assist.h"
static void link(){
    using namespace badge::phone;
    Request q{Locate,0xabcd1234};uint8_t b[8];q.bytes(b);
    assert(b[0]==1 && b[1]==2 && b[2]==15 && b[3]==25 && u32(b+4)==q.id);
    uint8_t c[]={17,52,18,205,171,0x80,0x85,0x74,0x67,0x80,0,9,8,7,6};
    uint8_t f[]={18,52,18,205,171,0,0,0,0,255,255,255,255,40,0,25,0,255,1,1};
    Reply r;assert(!r.take(q,f,20,99) && !r.take({Pair,q.id},c,15,99));
    assert(!r.take({Locate,5},c,15,99) && !r.take(q,c,14,99));
    assert(r.take(q,c,15,1000) && !r.complete && !r.take(q,c,15,1100));
    assert(!r.take(q,f,19,1100) && !r.take(q,f,20,6001));
    assert(r.take(q,f,20,1180) && r.complete && r.lon==-1 && r.age==257 && !r.take(q,f,20,1181));
    assert(r.usable(1550,false,0) && !r.usable(1550,true,900) && !r.usable(6100,false,0));
    Planner p;assert(!p.due(50000,50000,true,false) && p.due(60000,60000,true,false));
    assert(!p.due(70000,70000,false,false) && p.due(70000,70000,false,true));
    p.start(UINT32_MAX-200000);p.result(false);
    assert(!p.due(999998,1200000,true,true) && p.due(1000000,1200000,true,false));
    p.result(true);assert(p.due(400000,600000,false,false));
}
int main(){
    link();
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
