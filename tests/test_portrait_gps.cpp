// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/nmea.h"
#include "../firmware/atlas_pro/src/badge_clock.h"
#include <cassert>
#include <cstdio>
#include <string>
using namespace badge;
static bool send(Nmea& n,std::string s,uint32_t now,NavFix& f){
    uint8_t c=0;for(char v:s)c^=v;char tail[8];snprintf(tail,sizeof(tail),"*%02X\r\n",c);
    bool ok=false;for(char v:"$"+s+tail)ok=n.feed(v,now,f)||ok;return ok;
}
static void clocks(){
    GpsClock c;char out[6];int writes=0;int64_t wall=0;
    auto get=[&]{return wall;};auto set=[&](int64_t t){++writes;wall=t;return true;};
    c.format(out,1774745940,60);assert(!*out);
    assert(!c.observe(0,0,100,100,get,set));
    assert(!c.observe(1774745940,0,100,19000,get,set)); // old UART backlog
    assert(c.observe(1774745940,125,0xfffffff0u,24,get,set));
    assert(wall==1774745940165000LL && writes==1);c.format(out,wall/1000000,60);assert(!strcmp(out,"01:59"));
    wall+=61000000; // internal oscillator only: crosses the Swiss spring-forward boundary
    c.format(out,wall/1000000,120);assert(!strcmp(out,"03:00"));
    assert(c.observe(1774746001,0,2000,2000,get,set) && writes==1); // no clock write for a small residual
    assert(c.observe(1792889940,0,4000,4000,get,set) && writes==2);
    c.format(out,wall/1000000,120);assert(!strcmp(out,"02:59"));c.format(out,1792890000,60);assert(!strcmp(out,"02:00"));
    c.format(out,1796947140,60);assert(!strcmp(out,"00:59"));c.format(out,0,60);assert(!*out);
    GpsClock fail;assert(!fail.observe(1774745940,0,1,1,get,[](int64_t){return false;}) && !fail.known);
}
int main(){clocks();Nmea n;NavFix f;
    assert(!send(n,"GNRMC,093015.00,V,,,,,,,101226,,,N",100,f));
    assert(!send(n,"GPGSV,1,1,07,01,10,120,23",110,f) && n.view==7);
    assert(!send(n,"GNGGA,093016,4722.000,N,00832.000,E,1,08,1.5,403.0,M,0,M,,",1000,f));
    assert(n.used==8 && n.quality==1 && !n.pull(1200,f));
    assert(send(n,"GNRMC,093016.00,A,4722.000,N,00832.000,E,40.0,95.0,101226,,,A",1210,f));
    assert(fabs(f.lat-47.3666667)<1e-6 && fabs(f.speed-20.5778)<.001 && f.sigma==6);
    assert(!n.pull(1420,f));assert(!send(n,"GNGGA,093016,4722.000,N,00832.000,E,1,08,1,403,M,0,M,,",1500,f));
    assert(!send(n,"GPGGA,093017,4722.000,N,00832.000,E,1,07,2.1,403,M,0,M,,",2000,f));
    assert(n.pull(2321,f) && f.speed==0 && n.fixes==2);
    assert(!send(n,"GNGGA,093018,,,,,0,00,99.99,,,,,,",3000,f) && !n.pull(3400,f));
    assert(!send(n,"GNRMC,093019,A,99999,N,00832.000,E,0,0,101226,,,A",4000,f));
    for(char c:std::string("$GNRMC,invalid*01\r\n"))assert(!n.feed(c,4000,f));
    assert(n.bad==1);
    assert(dated("101226",0)==1796860800 && dated("290224",0)==1709164800);
    for(auto invalid:{"","000000","290223","311126","322426","12ab26"})assert(!dated(invalid,0));
    uint32_t tod;assert(!epoch("246000",tod) && !epoch("126060",tod));
    assert(send(n,"GNRMC,093020,A,4722.000,N,00832.000,E,,,101226,,,A",5000,f));
    assert(!f.hasSpeed && !f.hasCourse && f.unixSeconds==1796860800+9*3600+30*60+20);
    assert(!send(n,"GNGGA,093021,4722.000,N,00832.000,E,1,09,1,0,M,0,M,,",6000,f));
    assert(n.pull(6330,f) && !f.hasSpeed && !f.unixSeconds);
    assert(send(n,"GNRMC,093021,A,4722.000,N,00832.000,E,0,,101226,,,A",6350,f) && f.hasSpeed && !f.hasCourse);
    assert(!send(n,"GNRMC,093021,A,4722.000,N,00832.000,E,0,,101226,,,A",6400,f));
    assert(!send(n,"GNRMC,093019,A,4722.000,N,00832.000,E,2,2,101226,,,A",6500,f));
    assert(send(n,"GNRMC,093022,A,4722.000,N,00832.000,E,25,,311126,,,A",7000,f) && f.hasSpeed && !f.unixSeconds);
    EpochTicks ticks;FixBatch batch;NavFix slow;slow.utc=86398500;batch.push(slow);
    slow.utc=86399500;batch.push(slow);slow.hasSpeed=true;batch.push(slow);slow.utc=500;batch.push(slow);
    unsigned count=0;batch.deliver(10000,ticks,[&](auto& fix,uint32_t at){assert(at==8000+1000*count && fix.hasSpeed==(count!=0));++count;});
    batch.deliver(10000,ticks,[&](auto&,uint32_t){assert(false);});assert(count==3);
    assert(ticks.at(1500,11067)==11000);assert(ticks.at(2500,12019)==12000);
    // Keep a bounded set of the freshest epochs in a long burst.
    for(unsigned i=0;i<20;++i){slow.utc=6000+1000*i;batch.push(slow);}
    count=0;batch.deliver(40000,ticks,[&](auto& fix,uint32_t at){assert(fix.utc==10000+1000*count && at==25000+1000*count);++count;});
    assert(count==16);
    Nmea datedOnly;NavFix pos;
    assert(!send(datedOnly,"GNGGA,093021,4722.000,N,00832.000,E,1,09,1,0,M,0,M,,",6300,pos));
    assert(datedOnly.pull(6630,pos) && !pos.unixSeconds);
    assert(send(datedOnly,"GNRMC,093021,A,4722.000,N,00832.000,E,,,101226,,,A",6750,pos) && pos.unixSeconds && !pos.hasSpeed);
    assert(!send(datedOnly,"GNRMC,093021,A,4722.000,N,00832.000,E,,,101226,,,A",6780,pos));
    SpeedReading speed;NavFix posOnly,measured;measured.hasSpeed=true;measured.speed=30;
    assert(speed.kmh(500)==-1);speed.observe(measured,1000);speed.observe(posOnly,2000);
    assert(speed.kmh(2100)==108 && speed.kmh(4000)==108 && speed.kmh(4001)==-1);
    measured.speed=.1f;speed.observe(measured,0xffffff00u);assert(speed.kmh(400)==0 && speed.kmh(4000)==-1);
    Nmea midnight;
    assert(send(midnight,"GNRMC,235959,A,4722.000,N,00832.000,E,2,2,101226,,,A",30000,f));
    auto then=f.unixSeconds;
    assert(send(midnight,"GNRMC,000000,A,4722.000,N,00832.000,E,2,2,111226,,,A",31000,f) && f.unixSeconds==then+1);
}
