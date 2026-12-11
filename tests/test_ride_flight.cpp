// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/ride_flight.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace badge;
struct IO {std::vector<uint8_t>* data;bool allowed=true,torn=false;bool safe(){return allowed;}
 bool read(unsigned at,void* out,unsigned n){if(at+n>data->size())return false;memcpy(out,data->data()+at,n);return true;}
 bool write(unsigned at,const void* src,unsigned n){if(!allowed || at+n>data->size())return false;
    if(torn)n/=2;
    for(unsigned i=0;i<n;++i)(*data)[at+i]&=((const uint8_t*)src)[i];
    return !torn;}};
int main(){using Log=FlightLog<IO>;std::vector<uint8_t> d(Log::Size,255);Log log{{&d}};assert(!log.resume());
    for(unsigned pos:{0u,4095u,84000u,Log::Start+120u,Log::Size-1u}){d[pos]=0x42;assert(!log.arm() && d[pos]==0x42);d[pos]=255;}
    log.io.allowed=false;assert(!log.arm());log.io.allowed=true;assert(log.arm() && log.next==0);
    FlightRow r;r.boot=37;r.ms=9000;r.x=4000;r.y=-3000;r.kind=1;assert(log.add(r));log.io.torn=true;assert(!log.add(r));
    Log next{{&d}};assert(next.resume() && next.next==2);assert(next.add(r));auto first=d;assert(next.arm() && next.next==3 && d==first);
    FlightRow good,bad;assert(next.io.read(Log::Data,&good,sizeof(good)) && next.io.read(Log::Data+sizeof(r),&bad,sizeof(bad)));
    assert(good.crc==ridebook::record_crc((uint8_t*)&good,76) && bad.crc!=ridebook::record_crc((uint8_t*)&bad,76));
    assert(next.blank(0,Log::Start));next.next=Log::Capacity;assert(!next.add(r) && d==first);d[0]=0xe9;assert(!next.resume() && !next.arm());
    printf("%u append-only 80-byte entries; protected occupied slot, app header, reset, torn write and full log.\n",Log::Capacity);
}
