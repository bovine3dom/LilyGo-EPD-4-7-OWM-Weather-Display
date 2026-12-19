// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/ride_media.h"
#include "../firmware/atlas_pro/src/route_audit.h"
#include "../firmware/atlas_pro/src/card_power.h"
#include "../firmware/atlas_pro/src/ride_volume.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <map>
#include <vector>
using namespace badge;
struct Flash {static constexpr unsigned Capacity=52377;unsigned next=0;bool enabled=true;std::vector<uint32_t> ids;
    bool room(unsigned n,unsigned reserve=0)const{return enabled && next<=Capacity && reserve<=Capacity-next && n<=Capacity-next-reserve;}
    bool add(FlightRow r){if(!room(1))return false;++next;ids.push_back(r.ms);return true;}};
struct Card {bool ok=true;unsigned calls=0;std::vector<FlightRow> data;
    bool commit(uint32_t boot,const FlightRow* r,unsigned n){++calls;if(!ok)return false;for(unsigned i=0;i<n;++i){assert(r[i].boot==boot && r[i].crc==ridebook::record_crc((uint8_t*)&r[i],76));data.push_back(r[i]);}return true;}};
struct Rig {Flash flash;Card card;RideMedia<Flash,Card> log{flash,card};std::array<FlightRow,FlightRow::BatchRows> buf;uint32_t t=0,id=0;
    Rig(){log.start(55,buf.data(),true);}
    bool write(uint8_t kind=1){FlightRow r;r.boot=55;r.ms=++id;r.kind=kind;return log.add(r);}
    void flush(bool eligible=true){t+=12000;log.tick(t,eligible,true);}};
void media(){
    Rig a;a.log.start(55,a.buf.data(),false);assert(!a.log.room() && !a.write());a.flush();assert(!a.card.calls && !a.flash.next);a.log.permit(true);
    // Eight hours under more pressure than the one-Hz receiver: exceed the full internal capacity.
    a.flash.next=6285;for(unsigned s=1;s<=8*3600;s++){for(int k=0;k<3;k++)assert(a.write(k==1?10:1));a.log.tick(s*1000,true);}a.t=28800000;a.flush();
    assert(a.log.synced==8*3600*3 && a.flash.next==Flash::Capacity-a.log.FlashSpare && !a.log.lost && !a.log.localOnly);
    for(size_t i=0;i<a.card.data.size();i++)assert(a.card.data[i].ms==i+2);
    assert(a.card.calls<=482); // After the flash reserve, one minute of SD-only records per commit.
    std::printf("8 h at three rows/s: %u SD commits for %u rows.\n",a.card.calls,a.log.synced);
    Rig light;
    for(unsigned s=1;s<=3600;s++){
        if(s%2==1)assert(light.write());
        light.log.tick(s*1000,true);
        assert(light.flash.next==light.id); // interrupting a mirrored batch loses zero rows
    }
    assert(light.card.calls==30 && light.log.pending>0);
    light.flush();assert(light.card.calls==31 && light.log.synced==1800 && !light.log.pending);
    Rig burst;
    for(unsigned k=0;k<256;k++)assert(burst.write());
    burst.log.tick(1,true);assert(burst.card.calls==1 && burst.log.synced==256);
    unsigned at=a.flash.next;a.card.ok=false;for(int k=0;k<8;k++)assert(a.write(10));a.flush();assert(a.flash.next==at+8 && !a.log.pending && a.log.localOnly==8);
    for(int k=0;k<20;k++){assert(a.write());assert(!a.log.tick(a.t+1000,true));}assert(a.log.localOnly==28 && a.log.errors==1 && !a.log.lost);
    a.card.ok=true;a.t+=120000;a.log.tick(a.t,true);assert(a.write());a.flush();assert(!strcmp(a.log.state(),"recording"));
    // A missing card preserves the 12,000 ordinary-record slots; a good card still receives raw packets after flash fills.
    Rig b;b.flash.next=Flash::Capacity;b.card.ok=false;assert(b.log.room(RawFlight::RoundRoom,RawFlight::Reserve));assert(b.write(10));b.flush();assert(!b.log.room() && !b.log.lost && b.log.pending==1);
    b.flash.next=Flash::Capacity-RawFlight::Reserve;assert(!b.log.room(1,RawFlight::Reserve) && b.log.room());b.card.ok=true;b.log.tick(b.t+120000,true);assert(b.write(10));b.flush();assert(b.log.synced==2 && b.card.data.front().ms==1);
    Rig c;assert(c.write());c.flush();c.flash.next=Flash::Capacity-100;assert(c.write());c.flush(false);assert(c.log.pending==0 && c.flash.ids.back()==2);
    Rig d;d.log.start(55,nullptr,true);assert(d.write());d.flush();assert(!d.card.calls && d.flash.next==1);
    d.flash.next=Flash::Capacity-RawFlight::Reserve;assert(!d.write(15) && !d.write(16) && !d.write(20) && d.write());
}
void forecasts(){
    Rig a;
    auto buildRows=[](FlightRow* r,unsigned n){
        for(unsigned i=0;i<n;++i){
            r[i]={};r[i].boot=55;r[i].kind=i?FlightRow::Points:FlightRow::Forecast;
        }
        return n;
    };
    auto build=[&](FlightRow* r){return buildRows(r,49);};
    constexpr unsigned Wide=2+512/4;
    auto wide=[&](FlightRow* r){return buildRows(r,Wide);};
    using Log=badge::card::RouteAudit;
    std::vector<FlightRow> spool(Log::Slots);
    Log journal;journal.buffer=spool.data();journal.boot=55;
    auto emit=[&](){journal.evidence(Log::BadgeFix,{},2,{});};
    for(unsigned i=0;i<Log::Slots+1;++i)emit();
    Rig stress;
    journal.drain(stress.log);
    assert(journal.lost==1 && journal.pending==Log::Slots && !stress.log.pending);
    assert(stress.write());stress.flush();
    journal.drain(stress.log);
    assert(stress.log.pending==stress.log.FlushRows && stress.log.forecast(Wide,wide));
    for(unsigned j=0;j<RawFlight::RoundRoom;++j)assert(stress.write(10));
    assert(stress.log.pending==stress.log.FlushRows+Wide+RawFlight::RoundRoom && !stress.log.localOnly);
    stress.flush();
    emit(); // The first loss leaves a detectable sequence gap across the ring wrap.
    while(journal.pending){journal.drain(stress.log);stress.flush();}
    assert(stress.card.data.back().tod==Log::Slots+2 && !stress.log.lost);
    auto mirror=stress.flash.next;
    emit();journal.drain(stress.log);stress.card.ok=false;stress.flush();
    assert(stress.log.discardedAudit==1 && !stress.log.pending && stress.flash.next==mirror);
    assert(!a.log.forecast(49,build)); // wait for first verified card batch
    assert(a.write());a.flush();assert(a.log.detailed());
    auto first=a.flash.next;
    assert(a.log.forecast(49,build) && a.log.forecast(49,build));
    assert(a.log.forecast(49,build) && a.log.forecast(49,build) && a.log.forecast(49,build));
    assert(a.log.forecast(49,build) && !a.log.forecast(49,build) && a.log.pending==294 && first==a.flash.next);
    assert(a.log.room(RawFlight::RoundRoom,RawFlight::Reserve));
    a.flush();assert(a.card.data.size()==295 && a.flash.next==first);
    Rig peak;assert(peak.write());peak.flush();peak.flash.next=Flash::Capacity;
    for(unsigned i=1;i<peak.log.FlushRows;++i)assert(peak.write());
    assert(peak.log.forecast(49,build)); // worst pre-flush query
    for(unsigned j=0;j<RawFlight::RoundRoom;++j)assert(peak.write(10));
    for(unsigned j=0;j<10;++j)peak.log.tick(20000+j,false);
    assert(peak.log.deferred==1 && peak.log.peak==368 && !peak.log.lost);
    peak.log.tick(20100,true);
    assert(peak.card.data.size()==369 && !peak.log.pending && !peak.log.localOnly);
    Rig trip;assert(trip.write());trip.flush();trip.flash.next=Flash::Capacity;
    unsigned oldMisses=0;
    for(unsigned s=1;s<=8*3600;++s){
        for(int j=0;j<3;++j)assert(trip.write());
        if(s%15==0){
            oldMisses+=trip.log.pending+49+RawFlight::RoundRoom>256;
            assert(trip.log.forecast(49,build));
        }
        trip.log.tick(trip.t+s*1000,true);
    }
    trip.flush();
    assert(oldMisses && !trip.log.lost && !trip.log.localOnly && trip.log.synced==1+86400+1920*49);
    printf("8 h at three rows/s plus all 1920 maximum forecasts: %u writes, peak %u.\n",trip.card.calls,trip.log.peak);
    // Six competing trains: five comparisons every second and all 512
    // forecast points. Add a 90-row search burst on each busy boundary.
    Rig field;assert(field.write());field.flush();field.flash.next=Flash::Capacity;
    unsigned start=journal.serial;
    for(unsigned s=1;s<=8*3600;++s){
        for(int j=0;j<3;++j)assert(field.write());
        if(s%15==0)assert(field.log.forecast(Wide,wide));
        for(unsigned j=1;j<6;++j)emit();
        bool safe=s%120!=0;
        if(!safe)for(int j=0;j<90;++j)emit();
        else journal.drain(field.log);
        field.log.tick(field.t+s*1000,safe);
    }
    do{journal.drain(field.log);field.flush();}while(journal.pending);
    assert(journal.lost==1 && !field.log.discardedAudit && !field.log.lost && !field.log.localOnly);
    assert(field.log.synced==1+86400+1920*Wide+journal.serial-start);
    printf("8 h with %u audit rows, %u total writes, peak %u.\n",journal.serial-start,field.card.calls,field.log.peak);
    assert(a.log.forecast(49,build));assert(a.write());assert(a.log.forecast(49,build));
    a.card.ok=false;a.flush();
    assert(a.log.discardedForecasts==2 && !a.log.pending && !a.log.lost);
    assert(a.flash.next==first+1 && a.log.localOnly==1 && !a.log.forecast(49,build));
    assert(!a.log.detailed());
    // The reserve remains usable even with a full internal mirror.
    Rig b;b.flash.next=Flash::Capacity;assert(b.write());b.flush();
    assert(b.log.forecast(49,build) && b.write());b.card.ok=false;b.flush();
    assert(b.log.pending==1 && b.buf[0].kind==1 && b.log.discardedForecasts==1);
    b.card.ok=true;b.log.tick(b.t+120000,true);
    assert(!b.log.pending && b.card.data.size()==2);
}
void checkpoint(){
    RideCheckpoint ride;FlightRow pose;pose.kind=RideCheckpoint::Pose;pose.boot=55;pose.ms=55555;pose.utc=1796860800;
    pose.station=72001;pose.x=343;pose.y=-200;pose.tod=5;
    ridebook::RideMeter meter(0);meter.elapsed_ms=100000;
    meter.visit_count=ridebook::RideMeter::Slots;
    for(unsigned i=0;i<meter.visit_count;++i)meter.visits[i]={1001+i,1000*i,1000*i+8000,true,false};
    assert(ride.capture(meter,{9,1796860700,0,UINT32_MAX,0,"IR35"}));
    assert(ride.parts()==13);
    Rig a;a.log.start(55,a.buf.data(),false);
    assert(!a.log.checkpoint(0,true,pose,ride) && !a.card.calls && !a.flash.next);
    a.log.permit(true);
    constexpr unsigned fill=FlightRow::BatchRows-2;
    for(unsigned i=0;i<fill;++i)assert(a.write());
    assert(a.log.checkpoint(0,true,pose,ride) && !a.log.pending && a.card.calls==2);
    auto& rows=a.card.data;assert(rows.size()==fill+1+ride.parts() && rows[fill].station==72001);
    std::vector<uint8_t> bytes;
    for(unsigned i=0;i<ride.parts();++i){
        auto& r=rows[fill+1+i];
        assert(r.kind==23 && r.boot==55 && r.ms==pose.ms && r.utc==pose.utc && r.sigma==i && r.groups==ride.parts());
        auto p=reinterpret_cast<uint8_t*>(&r)+RawFlight::Start;bytes.insert(bytes.end(),p,p+r.listed);
    }
    assert(ridebook::valid_record(bytes.data(),bytes.size()) && bytes.size()==ride.size && !memcmp(bytes.data(),ride.bytes,ride.size));
    // Card absent: mirror or fall back to flash. A fresh card can take the next checkpoint immediately.
    Rig b;b.card.ok=false;b.flash.next=Flash::Capacity-100;assert(b.write());
    assert(b.log.checkpoint(0,true,pose,ride) && b.log.errors==1 && !b.log.pending && b.log.localOnly==15);
    b.card.ok=true;assert(b.log.checkpoint(1,true,pose,{}));assert(b.log.synced==1 && b.card.data[0].kind==22);
    // Retain an SD-only batch when both stores fail. Repeated attempts cannot fill the queue with duplicates.
    Rig c;c.flash.next=Flash::Capacity;c.card.ok=false;assert(c.write());
    assert(!c.log.checkpoint(0,true,pose,ride) && c.log.pending==15 && !c.log.lost);
    assert(!c.log.checkpoint(1,true,pose,ride) && c.log.pending==15 && !c.log.lost);
    c.card.ok=true;assert(c.log.checkpoint(2,true,pose,{}));assert(c.log.synced==16 && c.card.data.front().ms==1);
    Rig d;assert(d.write());assert(d.log.checkpoint(0,false,pose,ride) && !d.card.calls && d.flash.next==15);
}
using Sector=std::array<uint8_t,512>;
void put(uint8_t* p,uint32_t k){for(int i=0;i<4;i++)p[i]=uint8_t(k>>(8*i));}
void volume(){std::map<uint32_t,Sector> blocks;uint32_t sectorCount=61132800;auto& m=blocks[0];auto& b=blocks[8192];
    m[510]=85;m[511]=170;m[450]=12;put(m.data()+454,8192);put(m.data()+458,61124608);
    b[0]=0xeb;b[510]=85;b[511]=170;b[12]=2;b[13]=64;b[14]=32;b[16]=2;put(b.data()+32,61124608);put(b.data()+36,9000);put(b.data()+44,2);put(b.data()+67,1234567);
    card::RideVolume v;auto check=[&]{return card::rideVolume(sectorCount,[&](uint32_t at,uint8_t* out){assert(at<sectorCount);if(!blocks.count(at))return false;memcpy(out,blocks[at].data(),512);return true;},v);};
    assert(check() && v.start==8192 && v.count==61124608 && v.id==1234567);m[466]=131;assert(!check());m[466]=0;
    put(m.data()+458,0xffffffff);assert(!check());put(m.data()+458,61124608);m[450]=0xee;assert(!check());m[450]=12;
    put(b.data()+36,1);assert(!check());put(b.data()+36,9000);put(b.data()+44,0);assert(!check());put(b.data()+44,2);
    m=b;assert(check() && v.start==0);m[510]=0;assert(!check());}
static void activity(const char* out){
    CardPower a;CardCounters c{};FlightRow r;
    FILE* f=out?fopen(out,"wb"):nullptr;assert(!out || f);
    auto sample=[&](uint32_t t,int rem=850,int current=-100,unsigned light=0){
        auto ready=a.sample(t,rem,current,3800,0,light,true,c,r);
        if(ready && f){r.boot=987;r.run=710;r.candidates=240;r.crc=ridebook::record_crc((uint8_t*)&r,76);
            assert(fwrite(&r,80,1,f)==1);}
        return ready;};
    assert(!sample(0) && !sample(3000) && !sample(18000)); // a long gap discards a partial interval
    a.gap();uint32_t t=UINT32_MAX-40000;c.bytes=UINT32_MAX-1023;
    assert(!sample(t));
    for(unsigned i=1;i<=12;++i){
        t+=5000;c.frames+=40;
        if(i==7){++c.reads;c.bytes+=4096;c.readMs+=600;c.hits+=32;c.bases++;}
        assert(sample(t,i<12?850:848,i<=6?-100:-140)==(i==12));
    }
    assert(r.kind==14 && r.flags==1 && r.date==60000 && r.predicted==-118 && r.course==2);
    assert(r.age==4096 && r.chain==1 && r.prior==600 && r.station==32 && r.delay==1 && r.tod==480);
    ++c.writes;c.writeMs+=120;c.synced+=50;
    for(unsigned i=1;i<=12;++i){t+=5000;assert(sample(t,-1,-140,i==7)==(i==12));}
    assert(r.flags==3 && r.course==INT16_MIN && r.x==1 && r.y==120 && r.spread==50 && !r.chain && !r.age);
    for(unsigned i=1;i<=12;++i){t+=5000;assert(sample(t,845,-140)==(i==12));}
    assert(!r.x && !r.chain && r.flags==1 && r.predicted==-140);
    if(f)fclose(f);
}
int main(int argc,char** argv){activity(argc>1?argv[1]:nullptr);media();forecasts();checkpoint();volume();puts("Eight-hour SD saturation, CRC, reserved flash, unplug/full card, retry, sleep and FAT32 volume guards passed.");}
