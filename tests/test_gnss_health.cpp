// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/nmea.h"
#include "../firmware/atlas_pro/src/gnss_probe.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using namespace badge;
using Bytes=std::vector<uint8_t>;

struct Port {
    Nmea nmea;GnssSky sky;ReceiverProbe probe;NavFix fix;
    void input(const Bytes& data,uint32_t now){for(uint8_t c:data){
        if(probe.byte(c,now))++nmea.bytes;else nmea.feed(char(c),now,fix,&sky);}}
    static Bytes sentence(const std::string& body,bool good=true){uint8_t sum=good?0:1;for(auto c:body)sum^=c;
        char end[8];std::snprintf(end,sizeof(end),"*%02X\r\n",sum);std::string line="$"+body+end;return {line.begin(),line.end()};}
    void send(const std::string& body,uint32_t now,bool good=true){input(sentence(body,good),now);}
};
static Bytes ubx(uint8_t id,const Bytes& p){Bytes b={0xb5,0x62,0x0a,id,uint8_t(p.size()),uint8_t(p.size()>>8)};
    b.insert(b.end(),p.begin(),p.end());uint8_t a=0,c=0;for(size_t i=2;i<b.size();++i){a+=b[i];c+=a;}b.push_back(a);b.push_back(c);return b;}
static Bytes cas(const Bytes& p,uint8_t cls=6,uint8_t id=7){assert(p.size()%4==0);Bytes b={0xba,0xce,uint8_t(p.size()),uint8_t(p.size()>>8),cls,id};b.insert(b.end(),p.begin(),p.end());
    uint32_t sum=0;for(size_t i=2;i<b.size();++i)sum+=uint32_t(b[i])<<(8*((i-2)%4));
    for(int i=0;i<4;++i)b.push_back(uint8_t(sum>>(8*i)));
    return b;}
static std::vector<Bytes> polls(ReceiverProbe& p){std::vector<Bytes> all;p.poll([&](auto* b,size_t s){all.emplace_back(b,b+s);});return all;}
static void sky(){Port p;const auto t=UINT32_MAX-2000;
    p.send("GPGSV,1,1,01,10,30,123,99",t,false);assert(p.nmea.bad==1 && p.sky.sample(t).signal==-1);
    p.send("GPGSV,2,1,05,01,40,120,31,02,08,035,,03,22,083,00,04,60,042,27,1",t);
    p.send("GPGSV,2,2,05,05,12,124,23,1",t);
    p.send("GPGSV,1,1,01,01,40,120,35,5",t+10); // same vehicle on a second signal
    p.send("GLGSV,1,1,02,65,57,330,32,66,34,121,,1",t+10);
    p.send("BDGSV,1,1,01,12,54,102,25",t+10);p.send("GBGSV,1,1,01,12,54,102,25",t+10);
    p.send("GNGSV,1,1,01,01,40,120,35",t+10); // mixed list can repeat a per-system list
    auto s=p.sky.sample(t+200);
    assert(s.listed==8 && s.signal==5 && s.over25==4 && s.best==35 && s.fourth==25);
    assert(s.bySystem[0]==3 && s.bySystem[1]==1 && s.bySystem[3]==1 && s.systems==(1+2+8+64));
    assert(s.split()==0x01020103u);
    p.send("GPGSV,1,1,01,01,40,120,16,5",t+300);s=p.sky.sample(t+301);assert(s.best==32 && s.fourth==25);
    p.send("GPGSV,1,3,08,99,10,100,98",t+400); // invalid page
    p.send("GPGSV,1,1,01,99,10,100,xx",t+400);assert(p.sky.sample(t+401).listed==8);
    p.send("GNGSA,A,3,,,,,,,,,,,,,1,1,1,1",t+500);p.send("GNGGA,093015,,,,,6,06,2.4,,,,,,",t+500);
    p.send("GNRMC,093015,A,4700.00,N,00900.00,E,20,45,111226,,,E",t+500);
    s=p.sky.sample(t+799);assert(s.quality==6 && s.used==6 && s.dimension==3 && s.rmc=='A' && s.mode=='E');
    assert(!p.nmea.fixes && p.nmea.ggaUtcMs==34215000 && !p.nmea.pull(t+900,p.fix));
    p.send("GNRMC,093016,V,,,,,,,111226,,,N",t+1000);assert(p.sky.sample(t+1200).mode=='N');
    p.send("GNTXT,01,01,02,ANTENNA OPEN",t+1200,false);assert(p.sky.antenna==GnssSky::Unreported);
    p.send("GNTXT,01,01,02,ANTENNA OPEN",t+1200);assert(p.sky.antenna==GnssSky::Open);
    p.send("GPTXT,01,01,02,ANTSTATUS=OK",t+1200);assert(p.sky.antenna==GnssSky::Ok);
    s=p.sky.sample(t+8000);assert(s.listed==-1 && s.quality==-1 && s.dimension==-1 && s.mode=='?');
    assert(s.split()==0 && !s.systems);
    // One GSV group arrived before the buffered fix and another after its
    // motion tick. Inspecting the old fix must leave the later signals intact.
    Port lag;auto base=UINT32_MAX-100;
    lag.send("GPGSV,1,1,01,09,40,120,31",base);
    lag.send("GLGSV,1,1,01,65,57,330,32",base+210);
    lag.send("GNGGA,093015,4700.00,N,00900.00,E,1,06,2.4,,,,,,",base+210);
    lag.send("GNRMC,093015,A,4700.00,N,00900.00,E,20,45,111226,,,A",base+210);
    assert(lag.sky.sample(base+50).signal==1);
    auto rx=lag.nmea.radioAt(base+50,lag.fix.utc);
    const auto& snapshot=lag.sky;
    auto logged=snapshot.sample(rx);
    assert(rx==base+210 && logged.quality==1 && logged.used==6 && logged.signal==2);
    assert(lag.nmea.radioAt(base+50,lag.fix.utc-1000)==base+50);
    assert(lag.nmea.radioAt(base-2000,lag.fix.utc)==base-2000);
    assert(snapshot.sample(base+300).signal==2 && snapshot.sample(base+6000).signal==-1);
    // A lost first or last page and an invalid strength field cannot
    // turn incomplete UART traffic into a report of zero signals.
    for(const char* item:{"GPGSV,2,2,05,12,50,245,","GPGSV,2,1,05,10,50,245,00",
                          "GPGSV,1,1,01,10,50,245,xx","GPGSV,1,1,04"}){
        Port partial;partial.send(item,t);
        assert(partial.sky.sample(t).signal==-1);
    }
    Port pages;
    pages.send("GPGSV,2,1,05,01,40,120,00,02,08,035,,03,22,083,00,04,60,042,,1",t);
    assert(pages.sky.sample(t).signal==-1);
    pages.send("GPGSV,2,2,05,05,12,124,,1",t+100);
    assert(pages.sky.sample(t+100).signal==0);
    p.send("GNGSV,1,1,00",t+8100);s=p.sky.sample(t+8200);assert(s.listed==0 && s.signal==0 && s.best==-1);
    p.send("GNGSV,1,1,01,12,50,245,21",t+8300);assert(p.sky.sample(t+8500).bySystem[6]==1);
    p.send("GNGGA,broken,,,,,0,00,99,,,,,,",t+9000);assert(p.nmea.ggaUtcMs==UINT32_MAX);
    p.send("GNRMC,093025,A,4700.00,N,00900.00,E,20,45,111226,,,A",t+9100);assert(p.nmea.fixes==1);
}
static void heights(){
    Port p;char text[8];const uint32_t t=UINT32_MAX-1500;
    for(unsigned i=0;i<5;++i){
        std::string tod="12000"+std::to_string(i),alt=i==2?"1600.0":"400.0";
        auto gga="GNGGA,"+tod+",4700.00,N,00900.00,E,1,09,1.3,"+alt+",M,45.0,M,,";
        auto rmc="GNRMC,"+tod+",A,4700.00,N,00900.00,E,20,45,111226,,,A";
        auto now=t+i*1000;p.send("GPGSA,A,3,05,21,31,12,18,29,,,,,,,2.56,1.21,2.25",now);
        if(i%2)p.send(rmc,now);
        p.send(gga,now);p.send(gga,now+5);
        if(!(i%2))p.send(rmc,now+40);
        if(i<2)assert(!std::isfinite(p.nmea.height.measured(now+60)));
        else assert(p.nmea.height.measured(now+60)==400); // Reject a spike and ignore same-epoch duplicates.
    }
    auto now=t+4100;p.nmea.height.format(text,now,415);assert(std::string(text)=="405m");
    p.nmea.height.format(text,now,1800);assert(std::string(text)=="400m");
    p.nmea.height.format(text,now+6000,1151);assert(std::string(text)=="~1150m");
    p.nmea.height.format(text,now+6000,NAN);assert(!*text);
    p.send("GPGSA,A,2,05,21,31,12,18,29,,,,,,,2.56,1.21,2.25",now);assert(!std::isfinite(p.nmea.height.measured(now)));
    Port bad;for(unsigned i=0;i<5;++i){
        std::string t0="12100"+std::to_string(i);
        bad.send("GPGSA,A,3,05,21,31,12,18,29,,,,,,,2.56,1.21,2.25",1000*i);
        for(auto tail:{"0,00,1.2,400,M","6,08,1.2,400,M","1,03,1.2,400,M","1,07,1.2,,M","1,07,1.2,400,F"})
            bad.send("GNGGA,"+t0+",4700.00,N,00900.00,E,"+tail+",45,M,,",1000*i);
    }assert(!std::isfinite(bad.nmea.height.measured(4500)));
}
static void receiver(){Port p;std::vector<Bytes> all={cas({}),ubx(4,{}),ubx(0x38,{})};
    assert(polls(p.probe)==all && p.probe.tried && p.probe.family==ReceiverProbe::Unidentified);
    Bytes nav(44);nav[4]=2;nav[5]=3;nav[6]=4;nav[8]=16;nav[11]=uint8_t(-5);nav[13]=5;
    auto broken=cas(nav);broken.back()^=9;p.input(broken,2);p.input(cas({}),3);assert(!p.probe.cfgReplies);
    p.input(cas({11,1,0,0},5,1),2);p.input(cas({8,7,0,0},5,1),3);
    p.probe.assistance.sending(32);
    p.input(cas({6,1,0,0},5,1),3);p.input(cas({8,7,0,0},5,0),3);
    auto& aid=p.probe.assistance;
    assert(aid.init==1 && aid.records==1 && aid.rejected==1 && aid.rejectMask==0x80000000u);
    p.input(cas(nav),4);assert(p.probe.family==ReceiverProbe::Casic && p.probe.mask==5 && p.probe.model==2 && p.probe.fixMode==3);
    assert(p.probe.minSv==4 && p.probe.minCn==16 && p.probe.minElev==-5 && p.probe.cfgReplies==1);
    assert(polls(p.probe)==std::vector<Bytes>{cas({})});
    Port u;u.input({0xb5,0x62,0x0a,4,255,255},0);u.input({0xba},2); // NMEA resumes on a failed sync
    u.send("GPGSV,1,1,01,01,40,120,35",2);assert(u.nmea.good==1 && u.sky.sample(2).best==35);
    u.input({0xb5,0x62,0x0a,4,40,0},10);u.send("GPGSV,1,1,01,01,40,120,35",511);assert(u.nmea.good==2);
    auto fake=Port::sentence("GNRMC,093025,A,4700.00,N,00900.00,E,20,45,111226,,,A");
    Bytes v(100);std::copy(fake.begin(),fake.end(),v.begin());u.input(ubx(4,v),1010);assert(u.probe.verReplies==1 && !u.nmea.fixes && u.nmea.good==2);
    Bytes rf(28);rf[1]=1;rf[5]=3;rf[6]=4;rf[7]=1;rf[16]=0x23;rf[17]=1;rf[18]=7;rf[19]=3;rf[20]=127;
    auto bad=ubx(0x38,rf);bad.back()^=1;u.input(bad,1050);assert(!u.probe.rfReplies);
    u.input(ubx(0x38,rf),1110);assert(u.probe.family==ReceiverProbe::Ublox && u.probe.rfReplies==1 && u.probe.noise==291 && u.probe.agc==775);
    assert(u.probe.interference==3 && u.probe.cw==127 && u.probe.antenna==GnssSky::Open && u.probe.antPower==1);
    assert(polls(u.probe)==std::vector<Bytes>{ubx(0x38,{})});
    u.send("GNRMC,093025,A,4700.00,N,00900.00,E,20,45,111226,,,A",1120);assert(u.nmea.fixes==1);
}
static void ring(){SkyLog log{};uint32_t start=UINT32_MAX-15000;for(unsigned i=0;i<=SkyLog::Slots;++i){
    SkyLog::Row r{start+i*10000,i,{},1,2,0};log.add(r);r.ms+=5000;r.frames=9999;log.add(r);}
    unsigned n=0;log.each([&](const SkyLog::Row& r){assert(r.frames==++n && r.ms==start+n*10000);});assert(n==SkyLog::Slots);
    static_assert(sizeof(SkyLog)<=16*1024,"PSRAM budget");}
struct Study {
    Port p;std::vector<Bytes> tx;std::vector<CasicSample> log;std::vector<bool> acks;
    uint32_t t=UINT32_MAX-4000;
    void tick(unsigned dt=0,bool on=true,bool fixed=false){t+=dt;p.probe.survey.tick(t,on,fixed,
        [&](const uint8_t* b,size_t n){tx.emplace_back(b,b+n);},[&](CasicSample s,bool ack){log.push_back(s);acks.push_back(ack);});}
    void reply(int cls,int id,Bytes b){p.input(cas(b,cls,id),t);}
    void ack(bool ok=true,uint8_t cmd=1){reply(5,ok?1:0,{6,cmd,0,0});}
    void identify(){tick(100,false);tick(0);tick(11999);assert(tx.empty());tick(1);assert(tx==std::vector<Bytes>{cas({})});
        Bytes b(44);b[13]=5;reply(6,7,b);tick(200);assert(log.empty());ack(true,7);tick();assert(log.size()==1 && log.back().a==5);}
    void next(int cls,int id){auto count=tx.size();tick(2499);assert(tx.size()==count);tick(1);
        assert(tx.size()==count+1 && tx.back()==cas({uint8_t(cls),uint8_t(id),255,255},6,1));}
};
static void study(){using S=CasicSample;Study v;v.identify();v.next(1,0);Bytes orbit(80);orbit[0]=42;orbit[6]=0;
    orbit[8]=0x23;orbit[9]=0x33;orbit[10]=0x32;orbit[40]=0x22;orbit[64]=3;
    auto bad=cas(orbit,1,0);bad.back()^=1;v.p.input(bad,v.t);v.ack();v.tick(200);assert(v.log.size()==1);
    v.reply(1,0,orbit);v.tick();auto s=v.log.back();assert(s.part==S::Status && s.result==S::Ok && s.clock==42 && s.b==2 && !s.c && s.d==1 && s.e==1 && s.f==1);
    v.next(1,0x20);Bytes sv(44);sv[4]=3;sv[5]=1;sv[10]=0xc1;sv[11]=1;sv[12]=29;
    sv[22]=0xd0;sv[23]=1;sv[24]=30;sv[34]=0xc0;sv[36]=18;
    v.ack();v.reply(1,0x20,sv);v.tick();s=v.log.back();assert(s.part==S::Gps && s.a==3 && s.b==1 && s.c==3 && s.d==2 && s.e==2 && s.f==1);
    // Wrong system in the GLONASS message; a rejected layout supplies no measurements to the report reader.
    v.next(1,0x22);v.reply(1,0x22,sv);v.ack();v.tick();assert(v.log.back().result==S::Layout);
    v.next(10,9);v.ack(false);v.tick(0,true,true);assert(v.log.back().result==S::Nack);
    auto count=v.tx.size();v.tick(299999);assert(v.tx.size()==count);v.tick(1);assert(v.tx.back()==cas({1,0,255,255},6,1));
    // A real NMEA fix coexists with binary queries. A receiver that never acknowledges stops further polls.
    v.p.send("GNRMC,093025,A,4700.00,N,00900.00,E,20,45,111226,,,A",v.t);assert(v.p.nmea.fixes==1);
    v.ack(true,7);v.tick(5001);assert(v.log.back().result==S::Timeout && !v.acks.back());count=v.tx.size();v.tick(999999);assert(v.tx.size()==count);
    Study nack;nack.tick();nack.tick(12000);nack.ack(false,7);nack.tick();nack.tick(300000);
    assert(nack.tx.size()==1 && nack.log.size()==1 && nack.log.back().result==S::Nack);
}
int main(){sky();heights();receiver();ring();study();}
