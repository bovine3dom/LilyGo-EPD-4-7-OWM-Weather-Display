// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/ride_fix.h"
#include <cassert>
#include <cstdio>
#include <string>
using namespace badge;
static void run(int baud,bool backlog,bool missing){
    Nmea nmea;NavFix f;FixBatch batch;EpochTicks ticks;RideEpochs epochs;SpeedReading speed;
    unsigned count=0,fallback=0;
    auto commit=[&](RideReading r){
        assert(count<3 && r.tod==(86399000+count*1000)%86400000 && r.utc==1797292799+count);
        if(missing && count==1)assert(std::isnan(r.kmh));
        else assert(std::abs(r.kmh-(count==1?74.08f:90.f))<.01f);
        ++count;
    };
    auto poll=[&](uint32_t t){
        if(nmea.pull(t,f))batch.push(f);
        batch.deliver(t,ticks,[&](const NavFix& nav,uint32_t tick){
            if(!nav.hasSpeed){
                ++fallback;
                if(nav.utc==86399000)assert(!nav.hasCourse && nav.speed==0);
                else assert(std::abs(nav.speed-25)<.02 && nav.hasCourse);
            }
            speed.observe(nav,tick);
            if(nav.utc==0 && nav.hasSpeed)assert(speed.kmh(tick)==74 && nav.course==3);
            epochs.push(rideReading(nav,tick,{},{},-1),commit);
        });
        epochs.drain(t,commit);
    };
    auto sentence=[&](const std::string& body,uint32_t t){
        unsigned check=0;for(char c:body)check^=uint8_t(c);
        char tail[12];std::snprintf(tail,sizeof(tail),"*%02X\r\n",check);
        for(char c:"$"+body+tail)if(nmea.feed(c,t,f))batch.push(f);
    };
    for(int i=0;i<3;++i){
        char pos[100];std::snprintf(pos,sizeof(pos),"%06d.00,%010.5f,N,00832.00000,E,",i?i-1:235959,4722.+i*25*60./111130);
        std::string coords=pos;
        auto at=[&](int n){return backlog?9000:5000+i*1000+(n*10000+baud-1)/baud;};
        sentence("GNGGA,"+coords+"1,08,1.0,403.0,M,0,M,,",at(74));
        if(!backlog)poll(at(74));
        if(at(645)>at(74)+320 || (!backlog && missing && i==1))poll(at(74)+320);
        if(missing && i==1)continue;
        coords.insert(10,"A,");
        sentence("GNRMC,"+coords+(i==1?"40,3,":"48.596,0,")+(i?"151226":"141226")+",,,A",at(645));
        if(!backlog)poll(at(645));
    }
    poll(9000);epochs.finish(commit);
    assert(count==3 && fallback==(!backlog && baud==9600?3u:unsigned(missing)));
}
int main(){
    for(int b:{9600,115200})for(bool backlog:{true,false})for(bool missing:{true,false})run(b,backlog,missing);
}
