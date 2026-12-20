// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/pcf_clock.h"
#include <cassert>
#include "../firmware/atlas_pro/src/ride_flight.h"
#include "../firmware/atlas_pro/src/phone_assist.h"
static void link(){
    using namespace badge::phone;
    Request q{Locate,0xabcd1234};uint8_t b[8];q.bytes(b);
    assert(b[0]==1 && b[1]==2 && b[2]==15 && b[3]==(128|25) && u32(b+4)==q.id);
    uint8_t c[]={17,52,18,205,171,0x80,0x85,0x74,0x67,0x80,0,9,8,7,6};
    uint8_t f[]={18,52,18,205,171,0,0,0,0,255,255,255,255,40,0,25,0,255,1,1};
    Reply r;assert(!r.take(q,f,20,99) && !r.take({Pair,q.id},c,15,99));
    assert(!r.take({Locate,5},c,15,99) && !r.take(q,c,14,99));
    assert(r.take(q,c,15,1000) && !r.complete && !r.take(q,c,15,1100));
    assert(!r.take(q,f,19,1100));
    Reply stalled=r;assert(stalled.take(q,f,20,6001) && stalled.position());
    assert(r.take(q,f,20,1180) && r.complete && r.lon==-1 && r.age==257 && !r.take(q,f,20,1181));
    assert(r.position() && r.advances(false,0) && !r.advances(true,900));
    PhoneHistory h;assert(h.insert(r) && !h.insert(stalled));
    // Same bfloat16 as the phone: 300 m, captured early in a 15 s burst.
    f[0]=0x13;f[13]=0x96;f[14]=0x43;f[18]=0x98;f[19]=0x3a;
    Reply broad;assert(broad.take(q,c,15,20000) && broad.take(q,f,20,20100));
    assert(broad.radius==300 && broad.age==15000 && broad.advances(true,4999));
    assert(!broad.advances(true,5000) && !broad.advances(true,5100));
    assert(h.insert(broad) && !h.insert(broad));
    auto duplicate=broad;duplicate.utcMs+=3000;duplicate.age+=3000;duplicate.at+=3000;
    assert(!h.insert(duplicate));
    auto old=broad;old.age=65535;assert(h.insert(old) && !old.advances(true,20000));
    badge::FlightRow row;row.ms=22200;broad.delivery(row,q,true);
    float radius=0;memcpy(&radius,&row.prior,sizeof radius);
    assert(row.tod==q.id && row.flags==(2|8|16) && row.age==17200 && radius==300 && row.x==-1);
    assert(row.utc*1000LL+row.chain==broad.utcMs-15000);
    for(auto invalid:{0u,0x7f80u,0x7fc0u,0xc100u}){
        f[13]=uint8_t(invalid);f[14]=uint8_t(invalid>>8);
        Reply bad;assert(bad.take(q,c,15,20000) && !bad.take(q,f,20,20100) && !bad.complete);
    }
    Request manual{Locate,q.id,true};manual.bytes(b);assert(b[2]==45);
    assert(manual.timeout(25000,0,0,false)==40000);
    assert(manual.timeout(39000,0,38900,true)==93900);
    assert(q.timeout(10000,0,0,false)==12000 && q.timeout(18000,0,11000,true)==36000);
    uint8_t report[18]{};memcpy(report,c,sizeof c);report[0]=16;report[15]=Budget;
    report[16]=0xa0;report[17]=5;Reply missed;
    assert(!missed.take(manual,report,18,100)); // 24:00
    --report[16];assert(!missed.take(q,report,18,100));
    assert(missed.take(manual,report,18,100) && missed.complete && missed.detail==1439);
    assert(outcome(missed.reason)==Limited && !missed.position() && !h.insert(missed));
    row={};row.ms=150;missed.delivery(row,manual,false);
    assert(row.flags==(2|4) && row.quality==Budget && row.candidates==1439 && row.x==INT32_MIN);
    Reply legacy;assert(legacy.take(manual,report,15,100) && legacy.complete && legacy.reason==None);
    Reply invalid;report[15]=255;assert(!invalid.take(manual,report,18,100));
    Request cache{CheckCache,q.id,false,false,true,false,true};cache.bytes(b);
    assert(b[0]==1 && b[1]==Sync && !b[2] && b[3]==22 && !cache.adaptive());
    assert(cache.timeout(9500,0,0,false)==12000);
    assert(cache.timeout(12000,0,0,true)==16000);
    assert(cache.timeout(15000,0,14000,true)==20000);
    assert(cache.timeout(100,UINT32_MAX-14000,50,true)==20051);
    Reply checked;
    assert(!checked.take(cache,c,15,100)); // GPS reply forbidden
    report[15]=3;assert(!checked.take(cache,report,16,100));
    report[15]=2;assert(!checked.take(q,report,16,100));
    assert(checked.take(cache,report,16,100) && checked.checked==2 && !checked.position());
    checked.delivery(row,cache,false);assert(row.flags==65 && row.candidates==2);
    Reply clock;assert(clock.take(cache,report,15,100) && !clock.checked);
    Request autoGps{Locate,q.id,false,true,true,true,true,true};
    autoGps.bytes(b);assert(b[2]==(128|25) && autoGps.seconds()==25);
    assert(autoGps.followsJourney(true) && manual.followsJourney(false) && cache.followsJourney(true));
    Request sync{Sync,q.id},pair{Pair,q.id};
    assert(sync.followsJourney(true) && !sync.followsJourney(false) && !pair.followsJourney(false));
    report[15]=LowBattery;report[16]=report[17]=0;
    Reply refused;assert(refused.take(autoGps,report,18,100) && refused.reason==LowBattery && refused.complete);
    refused.delivery(row,autoGps,false);assert(row.quality==LowBattery && row.flags==2);
    Reply older;assert(older.take(autoGps,report,15,100) && older.reason==None);
    report[15]=Acquired;
    Reply position;assert(!position.take(autoGps,report,18,100));
    report[0]=17;
    assert(!position.take(q,report,18,100));
    assert(position.take(autoGps,report,18,100) && !position.complete && position.reason==Acquired);
    f[13]=0x96;f[14]=0x43;
    assert(position.take(autoGps,f,20,120) && position.position());
    report[15]=LowBattery;Reply partial;
    assert(partial.take(autoGps,report,18,100) && partial.take(autoGps,f,20,120));
    assert(partial.reason==LowBattery && partial.position());
    Planner p;assert(!p.remaining(50000));
    p.start(UINT32_MAX-200000);p.result(false,UINT32_MAX-188000);
    assert(p.remaining(999998)==1 && !p.remaining(1000000));
    // Discovery took 11 s. The next connection could take less than one.
    // Wait ten minutes from the reply, even for an Endurance retry.
    p.start(1000000);p.result(true,1028000);
    assert(p.remaining(1600000)==28000 && p.remaining(1627999)==1);
    assert(!p.remaining(1628000));
    p.start(UINT32_MAX-30000);p.result(true,UINT32_MAX-1000);
    assert(p.remaining(598998)==1 && !p.remaining(598999));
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
