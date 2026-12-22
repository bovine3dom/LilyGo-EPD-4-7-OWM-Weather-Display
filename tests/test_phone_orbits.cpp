// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/phone_cache.h"
#include "../tools/ridebook/local_codes.hpp"
#include "../firmware/atlas_pro/src/journey_input.h"
#include "../firmware/atlas_pro/src/receiver_aid.h"
#include <cassert>
#include <cstdio>
using namespace ridebook::pixel;
using namespace badge::phone;
static constexpr int week=2300,tow=32000;
static constexpr int64_t stamp=EpochMs+(week*604800LL+tow-18)*1000;
static constexpr Request q{Locate,0xabcd1234,false,true};
static void put(uint8_t* p,uint32_t v){
    for(int i=0;i<4;i++)p[i]=v>>(8*i);
}
static SignalFrame frame(unsigned op,unsigned sv=0){
    SignalFrame f{1234,{}};auto p=f.bytes;*p=op;put(p+1,q.id);p[5]=sv;return f;
}
static bool send(SignalStream& stream,unsigned sv,unsigned sub,unsigned issue,unsigned health=0){
    uint32_t w[10]={0x8b0000u,sub<<2};
    if(sub==1){
        w[2]=(week%1024<<14)|(health<<2);w[7]=(issue<<16)|(tow/16);
    }else if(sub==2){
        w[2]=issue<<16;w[3]=(sv-1)*32;
        unsigned r=5154u<<19;w[7]=r>>24;w[8]=r&0xffffff;w[9]=(tow/16)<<8;
    }else{
        w[4]=38;w[2]=sv*20;w[6]=11;w[7]=56789;w[9]=issue<<16;
    }
    uint8_t bytes[40];
    bool inverse=true;
    for(int i=0;i<10;i++){
        uint32_t x=((w[i]^(inverse?0xffffff:0))<<6)|(i&1);
        for(unsigned j=0;j<4;++j)bytes[4*i+j]=x>>(24-8*j);
        inverse=x&1;
    }
    for(unsigned i=0;i<3;i++){
        auto f=frame(0x20+i,sv);
        memcpy(f.bytes+6,bytes+14*i,i<2?14:12);
        if(i==2){
            f.bytes[18]=sub;f.bytes[19]=1;
            auto event=stream.take(f);
            assert(event==SignalStream::Orbit || event==SignalStream::Broadcast);
            auto row=stream.broadcast(f,99,q.id,event);
            assert(row.kind==20 && row.boot==99 && row.ms==f.at && row.tod==q.id);
            assert(row.listed==sv && row.sigma==sub && row.groups==1 && row.flags==(event==SignalStream::Orbit));
            assert(!memcmp(reinterpret_cast<const uint8_t*>(&row)+20,bytes,40));
            return event==SignalStream::Orbit;
        }
        assert(stream.take(f)==SignalStream::None);
    }
    return false;
}
static void persistence(){
    SignalStream s;
    for(unsigned sv:{1,2})for(unsigned j:{1,2,3})send(s,sv,j,87);
    send(s,2,1,88);send(s,3,2,5);
    OrbitCache saved;
    saved.save(s,1234+30000,stamp);
    assert(saved.n==8 && saved.size()==280);
    // Cold boot: fresh tick near zero, both issues survive.
    SignalStream r;
    assert(saved.restore(r,saved.size(),3,stamp+60000));
    assert(r.nav.ready(stamp)==2);
    auto& ch=r.nav.channels[1];
    assert(ch.issue==88 && ch.activeIssue==87 && ch.freshParts(3)==1);
    assert(ch.active.node==s.nav.channels[1].active.node);
    assert(ch.freshParts(3+7200000-90000)==1 && !ch.freshParts(4+7200000-90000));
    assert(!send(r,2,2,88) && send(r,2,3,88) && ch.activeIssue==88);
    assert(!send(r,3,1,5) && send(r,3,3,5));
    // A re-save cannot extend the age of an earlier part.
    OrbitCache again;again.save(r,1234,stamp+61231);
    SignalStream twice;
    assert(again.restore(twice,again.size(),4,stamp+100000));
    assert(twice.nav.channels[0].freshParts(4+7200000-130000)==7);
    assert(!twice.nav.channels[0].freshParts(5+7200000-130000));
    SignalStream empty;
    assert(!saved.restore(empty,saved.size()-1,0,stamp));
    assert(!saved.restore(empty,saved.size(),0,0));
    assert(!saved.restore(empty,saved.size(),0,stamp-60000));
    assert(saved.restore(empty,saved.size(),0,stamp+7201000));
    assert(!empty.nav.ready(stamp) && !empty.nav.channels[0].mask);
    saved.parts[0].data[0]^=1;assert(!saved.restore(empty,saved.size(),0,stamp));
    send(s,2,1,88,1);saved.save(s,1235,stamp);
    assert(saved.restore(empty,saved.size(),0,stamp) && empty.nav.ready(stamp)==1);
    // Legacy SD records pair with the request clock, including across tick wrap.
    badge::FlightRow rows[4];
    auto seal=[](auto& r){r.crc=ridebook::record_crc(reinterpret_cast<uint8_t*>(&r),offsetof(badge::FlightRow,crc));};
    for(unsigned j=0;j<3;++j){
        send(s,10,j+1,91);auto f=frame(0x22,10);f.bytes[18]=j+1;f.bytes[19]=1;
        f.at=UINT32_MAX-499;
        rows[j]=s.broadcast(f,99,q.id,SignalStream::Broadcast);seal(rows[j]);
    }
    auto& clock=rows[3];clock.kind=19;clock.boot=99;clock.ms=500;clock.age=15000;
    clock.tod=q.id;clock.utc=stamp/1000-15;clock.chain=0;seal(clock);
    SignalStream recovered;
    assert(OrbitCache::recover(recovered,rows,4,50,stamp)==3);
    assert(recovered.nav.ready(stamp)==1 && recovered.nav.channels[9].at[2]==50u-1000u);
    rows[0].ms++;assert(OrbitCache::recover(recovered,rows,4,50,stamp)==2);
    clock.boot++;seal(clock);assert(!OrbitCache::recover(recovered,rows,4,50,stamp));
}
static void partialTimes(Epoch e,const Orbits& nav,XYZ truth,XYZ other){
    auto original=e;
    RangePanel panel;
    for(unsigned i=0;i<e.n;++i)e.rows[i].txNs=Code::NoTow|Code::Ambiguous|(e.rows[i].txNs%1000000);
    // No receiver solution and no decoded time. A shared error in the
    // wall time acts along the satellite range rates, once per epoch.
    e.utcMs+=800;
    RangeObservation saved[4];
    assert(panel.prepare(e,nav,[&](unsigned i,auto& r){saved[i]=r;}));
    assert(!panel.timed && panel.n==4);
    for(auto& r:saved)assert(r.m.txNs&Code::Wall);
    auto loose=panel.cost(truth);
    assert(loose<panel.cost(other));
    panel.noise.wallSeconds=.001f;
    assert(panel.prepare(e,nav) && panel.cost(truth)>loose);
    panel.noise={};
    // A bit sync changes the number of whole milliseconds in the
    // transmitted value. The code likelihood must stay periodic.
    e.rows[0].txNs+=13000000;
    assert(panel.prepare(e,nav) && fabs(panel.cost(truth)-loose)<1.e-9);
    e.rows[1].txNs=original.rows[1].txNs|Code::Ambiguous;
    assert(panel.prepare(e,nav,[&](unsigned i,auto& r){saved[i]=r;}));
    for(auto& r:saved)assert(!(r.m.txNs&Code::Wall));
    assert(!panel.timed && panel.cost(truth)<panel.cost(other));
    auto coarse=panel.cost(other);
    e.utcMs-=800;
    assert(panel.prepare(e,nav) && panel.cost(other)==coarse);
    // A phase arriving before the two complete channels must not
    // become their range reference, even on the opposite side of Sunday.
    e.rows[1]=original.rows[1];e.rows[3]=original.rows[3];
    assert(panel.prepare(e,nav) && panel.timed==2);
    auto mixed=panel.cost(other);
    assert(panel.cost(truth)<mixed);
    std::reverse(e.rows,e.rows+e.n);
    assert(panel.prepare(e,nav) && fabs(panel.cost(other)-mixed)<1.e-8);
    panel.noise.phasePower=0;
    auto timed=panel.cost(other);
    assert(timed<mixed);
    std::swap(e.rows[1],e.rows[2]);e.n=2;
    assert(panel.prepare(e,nav) && panel.timed==2 && panel.cost(other)==timed);
    e.n=3;e.rows[2].txNs=1LL<<55;
    assert(panel.prepare(e,nav) && panel.n==2);
    e.utcMs=EpochMs+(week*604800LL-18)*1000+5;
    e.rows[0].txNs=Code::Ambiguous|(WeekNs-65000000);
    e.rows[1].txNs=Code::NoTow|3333;
    auto t=e.timing();
    assert(!t.wall && t.ns==week*WeekNs-65000000);
}
static void test(){
    persistence();
    uint8_t b[8];q.bytes(b);assert(b[2]==15 && b[3]==217);
    assert(q.timeout(11100,0,0,false)==12000 && q.timeout(12000,0,11000,true)==36000);
    auto f=frame(0x20,1);
    Request enabled=q;enabled.history=true;enabled.bytes(b);
    assert(b[3]==(128|64|24) && b[2]==25 && enabled.adaptive());
    assert(enabled.timeout(13000,1000,12000,true)==46000);
    auto manual=enabled;manual.manual=true;manual.bytes(b);
    assert(b[2]==45 && !manual.adaptive() && manual.timeout(13000,1000,12000,true)==66000);
    auto header0=frame(0x2a);put(header0.bytes+5,1700000000);put(header0.bytes+11,600000);
    auto body=frame(0x2b);body.bytes[13]=0x20;body.bytes[14]=0x41;
    assert(SignalFrame::valid(enabled,header0.bytes,15) && !SignalFrame::valid(q,header0.bytes,15));
    assert(!SignalFrame::valid(enabled,header0.bytes,14) && SignalFrame::valid(enabled,body.bytes,18));
    assert(!SignalFrame::valid(enabled,body.bytes,20) && !SignalFrame::valid(q,body.bytes,18));
    Historical old;
    assert(!old.take(body) && !old.take(header0) && !old.take(f) && !old.take(body));
    assert(!old.take(header0) && old.take(body) && !old.take(body));
    assert(old.fix.age==600000 && old.fix.stamp()==1700000000000LL && old.fix.radius==10);
    PhoneHistory log;
    assert(log.currentTrip(old.fix,2000));
    log.resetTrip(100);assert(!log.currentTrip(old.fix,2000));
    old.fix.age=UINT32_MAX-1;assert(old.fix.ageAt(2000)==UINT32_MAX);
    assert(SignalFrame::valid(q,f.bytes,20) && !SignalFrame::valid(q,f.bytes,19));
    assert(!SignalFrame::valid({Sync,q.id,false,true},f.bytes,20));
    Request check{CheckCache,q.id,false,false,true,false,true};
    assert(!SignalFrame::valid(check,f.bytes,20));
    assert(SignalFrame::valid(check,frame(0x2a).bytes,15));
    assert(SignalFrame::valid(check,frame(0x29).bytes,18));
    assert(!SignalFrame::valid(check,frame(0x27).bytes,16));
    assert(!SignalFrame::valid({Locate,q.id+1,false,true},f.bytes,20));
    assert(!SignalFrame::valid({Locate,q.id},f.bytes,20));
    SignalStream s;
    // A disconnect after two packets leaves a fragment, not a broadcast.
    s.take(frame(0x20,1));s.take(frame(0x21,1));s.begin();
    assert(s.take(frame(0x22,1))==SignalStream::None);
    assert(!SignalFrame::valid(q,frame(0x29).bytes,5));
    auto header=frame(0x25,0);
    assert(s.take(header)==SignalStream::Survey && !s.sky.seen && !s.sky.n);
    header.bytes[5]=6;header.bytes[6]=11;assert(s.take(header)==SignalStream::None);
    auto rays=frame(0x26);rays.bytes[7]=35;rays.bytes[10]=0x8f;
    assert(s.take(rays)==SignalStream::None && s.take(rays)==SignalStream::Survey);
    assert(s.sky.n==6 && s.sky.seen==3 && s.sky.good==2 && s.sky.gl==1 && s.sky.at==1223);
    auto& nav=s.nav;
    for(unsigned sv:{1,2,3,4}){
        assert(!send(s,sv,2,5) && !send(s,sv,1,6) && !send(s,sv,3,6));
        // Two subframes in one request. A later request can fill the gap
        // while the first two are still valid for this satellite and issue.
        s.begin();
        auto& ch=nav.channels[sv-1];
        assert(ch.freshParts(1234+7200000)==5 && !ch.freshParts(1234+7200001));
        assert(send(s,sv,2,6));
        assert(!send(s,sv,1,7)); // keep the previous solution through a change of issue
    }
    unsigned reported=0;
    nav.inspect(1234,stamp,[&](unsigned sv,unsigned issue,unsigned parts,int active){
        assert(sv==++reported && issue==7 && parts==1 && active==6);
    });
    assert(reported==4);
    nav.inspect(1234+7201000,stamp+7201000,[](unsigned,unsigned,unsigned,int){assert(false);});
    assert(nav.ready(stamp)==4 && nav.ready(stamp+7200000)==4 && nav.ready(stamp+7201000)==0);
    auto o=nav.channels[0].active;
    Orbit reencoded;
    auto aid=badge::ReceiverAid::live(nav.channels[0],1);
    assert(aid.intact());aid.decode(reencoded);
    assert(o.omega!=0 && reencoded.omega==o.omega);
    assert(!o.valid(week+1,tow) && diffNs(WeekNs-50)==-50);
    Epoch e;
    e.utcMs=stamp;
    XYZ truth=ecef(47,8,400),other=ecef(47.05,8,400);
    RangePanel panel;
    for(unsigned i=0;i<4;++i){
        double tx=tow-.075,clock;
        auto& orbit=nav.channels[i].active;
        for(int j=0;j<4;++j){
            auto sv=orbit.transmit(tx,clock);
            tx=tow-(geometric(truth,sv)-clock)/C;
        }
        e.rows[e.n++]={llround(tx*1e9),0,3,35,0,0,i+1};
        if(!i){assert(!panel.prepare(e,nav));continue;}
        assert(panel.prepare(e,nav));
        assert(panel.cost(truth)<.0001 && panel.cost(other)>3);
        double loss=panel.cost(other);
        for(unsigned k=0;k<e.n;++k)e.rows[k].offsetNs+=30000;
        std::swap(e.rows[0],e.rows[i]);
        assert(panel.prepare(e,nav) && fabs(panel.cost(other)-loss)<1e-8);
        for(unsigned k=0;k<e.n;++k)e.rows[k].offsetNs-=30000;
    }
    partialTimes(e,nav,truth,other);
    for(unsigned i=0;i<4;++i){e.rows[i].rate=100*i;e.rows[i].rateSigma=1;}
    assert(panel.prepare(e,nav));double cost=panel.cost(truth);
    for(auto& row:e.rows)row.rate-=67;
    assert(panel.prepare(e,nav) && fabs(cost-panel.cost(truth))<1e-8);
    assert(panel.noise.weight(.5f)<panel.noise.weight(10) && panel.noise.weight(10)<panel.noise.weight(-1));
    // Freeze the satellite state, not the model's likelihood. A later
    // orbit update or different noise setting can never leak into the file.
    auto raw=e;
    for(int mode:{0,1,2}){
        e=raw;
        if(mode)for(unsigned i=0;i<e.n;++i)e.rows[i].txNs=Code::NoTow|(e.rows[i].txNs%1000000);
        if(mode==2)e.rows[0]=raw.rows[0];
        RangeObservation channels[4];
        assert(panel.prepare(e,nav,[&](unsigned i,auto& a){channels[i]=a;}));
        badge::FlightRow rows[9];unsigned at=0;
        e.at=uint32_t(0-45000);
        RangeRecord::write(78,10000,809,e,channels,RangeRecord::Eligible,521,[&](auto r){rows[at++]=r;});
        assert(at==RangeRecord::size(e.n) && rows[0].age==55000 && rows[0].tod==809);
        badge::history::Inputs read;badge::history::Input input;
        RangePanel saved;RangePanel::Reference ref;
        for(auto& row:rows)if(read.read(row,input)){
            auto& p=input.channel;
            assert(input.kind==badge::history::Input::Channel && !input.utc && input.when==10000);
            assert(p.at==e.at && p.utcMs==e.utcMs && p.index==saved.n && p.nearest==521 && p.count==4);
            assert(memcmp(&p.channel,&channels[p.index],sizeof(p.channel))==0);
            saved.add(p.channel,ref);
        }
        assert(saved.n==4 && saved.cost(other)==panel.cost(other) && saved.cost(truth)==panel.cost(truth));
        saved.noise.ratePower=0;assert(saved.cost(truth)<panel.cost(truth));
        for(auto type:{RangeRecord::Unresolved,RangeRecord::Shared}){
            rows[0].flags=type;
            for(auto& r:rows)assert(!read.read(r,input));
        }
        rows[0].flags=RangeRecord::Eligible;
        for(unsigned i=0;i<at;++i)if(i!=1)assert(!read.read(rows[i],input)); // torn first satellite
        rows[2].boot++;for(auto& r:rows)assert(!read.read(r,input));
    }
    e=raw;e.utcMs+=100000;assert(!panel.prepare(e,nav));
    assert(!send(s,3,1,7,1) && nav.ready(stamp)==3);
    SignalQueue queue;queue.reset();
    for(unsigned i=0;i<130;++i)assert(queue.push(f.bytes,20,i)==(i<128));
    assert(queue.losses==2);
    for(unsigned i=0;i<128;++i)assert(queue.pop(f) && f.at==i);
    assert(!queue.pop(f));
}
static void nearby(){
    // Freeze orbit and clock arithmetic in double, then compare the
    // likelihood across an entire expansion patch, including its corners.
    double worst=0;
    for(int mode:{0,1,2})for(double lat:{0.,47.,72.,-35.})for(double lon:{-2.,8.,134.}){
        auto truth=ecef(lat,lon,300);
        RangePanel panel;RangePanel::Reference ref;
        for(unsigned i=0;i<12;++i){
            RangeObservation o;
            o.xyz=XYZ{cos(i*2.),sin(i*2.),sin(i*.7)}*2.2e7;
            o.velocity={-1100.+i*240,2200.,2000.};o.ura=RangeObservation::Broadcast;
            double range=geometric(truth,o.xyz);
            o.m={1000000000000LL-llround(range*1.e9/C),0,15,32,float((o.xyz-truth).dot(o.velocity)/range),.5f,i+1};
            if(mode==1 || (mode==2 && i%2==0))
                o.m.txNs=(o.m.txNs%1000000)|Code::NoTow|(mode==1?Code::Wall:0);
            panel.add(o,ref);
            if(i!=1 && i!=11)continue;
            LocalCodes patch(panel);patch.centre(lat,lon,300);
            for(double a:{-.0007,-.00001,0.,.0007})for(double b:{-.0007,0.,.00001,.0007}){
                double k=180/Pi,da=.000003,db=-.000004;
                auto p=ecef(lat+b*k,lon+a*k,300),d=ecef(lat+(b+db)*k,lon+(a+da)*k,300)-p;
                auto v=d*(1/d.norm());
                for(float h:{25.f,400.f})for(float speed:{0.f,80.f}){
                    auto exact=panel.cost(p,v*speed,h,v*5);
                    float fast=patch.cost(a,b,da,db,speed,5,h);
                    assert(std::isfinite(fast));
                    worst=std::max(worst,fabs(fast-exact));
                }
            }
        }
    }
    if(worst>.001)fprintf(stderr,"Local code cost difference: %.8g\n",worst);
    assert(worst<.001);
}
// Counterfactual availability with the recorded forecast transfers. Keep
// unresolved epochs until the next transfer, like the live 64-slot ring.
static void recordedLocks(){
    SignalStream stream;RangePanel panel;
    Epoch pending[64];
    unsigned first=0,count=0,immediate=0,later=0,single=0,expired=0,phase=0,wall=0;
    auto ready=[&](const Epoch& e){
        RangeObservation channels[Epoch::Limit];
        if(!panel.prepare(e,stream.nav,[&](unsigned i,auto& r){channels[i]=r;}))return false;
        phase+=panel.timed<2;
        wall+=e.timing().wall;
        RangeRecord::Decoder replay;RangePiece p;
        RangePanel saved;RangePanel::Reference ref;
        RangeRecord::write(78,10000,809,e,channels,RangeRecord::Eligible,UINT32_MAX,[&](auto r){
            if(replay.take(r,p))saved.add(p.channel,ref);
        });
        auto site=ecef(47,8,300);
        assert(saved.n==panel.n && saved.timed==panel.timed && saved.cost(site)==panel.cost(site));
        return true;
    };
    for(int n;(n=getchar())!=EOF;){
        if(!n){
            uint8_t header[9];assert(fread(header,1,9,stdin)==9);
            ForecastPage page;page.start=u32(header);
            for(unsigned i=0;i<header[8];++i){
                PredictedGps sv;assert(fread(sv.bytes,1,82,stdin)==82);
                assert(page.add(sv,u32(header+4)));
            }
            assert(page.intact());
            if(!page.newerThan(stream.nav.forecast))continue;
            stream.nav.forecast=page;
            unsigned keep=0;
            for(unsigned j=0;j<count;++j){
                auto& e=pending[(first+j)%64];
                if(ready(e))++later;
                else pending[(first+keep++)%64]=e;
            }
            count=keep;
            continue;
        }
        SignalFrame f{};
        assert(n<=20 && fread(f.bytes,1,n,stdin)==unsigned(n) && SignalFrame::valid(q,f.bytes,n));
        if(stream.take(f)!=SignalStream::Codes)continue;
        auto& e=stream.epoch;
        if(e.n<2){++single;continue;}
        if(ready(e)){++immediate;continue;}
        if(count==64){first=(first+1)%64;--count;++expired;}
        pending[(first+count++)%64]=e;
    }
    printf("Single %u, pairs at receipt %u, after later page %u, pending %u, expired %u; "
           "pairs needing phase %u, wall time only %u\n",single,immediate,later,count,expired,phase,wall);
}
static void rolling(){
    Request motion{MotionOnly,q.id};uint8_t header[9]{};
    assert(motion.read(header,false)==8 && motion.read(header,true)==8 && header[1]==Sync &&
           !header[2] && header[3]==21 && !motion.seconds() && motion.followsJourney(true));
    assert(motion.timeout(0,0,0,false)==12000 && motion.timeout(0,0,0,true)==16000);
    Request check{CheckCache,q.id,false,false,true};
    assert(check.read(header,true)==9 && header[8]==3 && header[3]==22 && !header[2]);
    auto f=frame(RollingBatch::Type);auto p=f.bytes;
    assert(!SignalFrame::valid(motion,p,12));
    SignalQueue queue;auto& box=queue.rolling;
    assert(!box.push(q,p,12,2000) && !box.push({Sync,q.id},p,12,2000));
    assert(!box.push(motion,p,11,2000) && !box.push(motion,p,21,2000));
    p[1]^=1;assert(!box.push(check,p,12,2000));p[1]^=1;
    p[10]=255;assert(!box.push(motion,p,12,2000));p[10]=0;
    p[11]=128;assert(!box.push(motion,p,12,2000));p[11]=0;
    for(int i=0;i<6;++i)assert(box.push(motion,p,20,2000));
    assert(!box.push(motion,p,12,2000) && !queue.losses);
    queue.reset();assert(!box.count);
    auto& b=box.frames[0];b.trim(2010,UINT32_MAX-4000);
    assert(b.first==7);
    auto row=b.record(7,2010,0x100);RollingBatch stored;
    assert(stored.decode(row) && stored.first==7 && stored.end==2000);
    row.listed=10;assert(!stored.decode(row));row.listed=9;
    row.groups=10;assert(!stored.decode(row));row.groups=7;
    row.age=120001;assert(!stored.decode(row));
    RollingWindow w;uint32_t t=UINT32_MAX-20000;
    assert(w.fits(0,20001,0) && w.fits(60000,0,0) && w.fits(0,0,0));
    assert(!w.fits(20000,0,0) && !w.fits(0,20000,0) && !w.fits(0,0,40000));
    assert(!w.due(t,90000,true,false));
    w.result(t,true,true);
    assert(!w.due(t+119999,90000,true,false) && w.due(t+120000,15000,true,false));
    assert(!w.due(t+120000,14999,true,false) && !w.due(t+120000,90000,false,false));
    assert(!w.due(t+120000,90000,true,true) && !w.due(t+600000,90000,true,false));
    w.result(t,false,false);
    assert(!w.due(t+239999,90000,true,false) && w.due(t+240000,90000,true,false));
    w.result(t,false,false);assert(!w.due(t+240000,90000,true,false));
    w.result(t,false,true);assert(w.due(t+120000,90000,true,false));
    w.result(t,true,false);assert(!w.due(t+120000,90000,true,false));
}
static void rollingWire(){
    badge::history::Inputs decoder;RollingHistory history;
    uint32_t fields[5];
    while(fread(fields,1,sizeof fields,stdin)==sizeof fields){
        auto [boot,id,kind,at,now]=fields;
        Request req{Kind(kind),id,false,kind==Locate,kind!=MotionOnly};
        RollingInbox box;
        for(int n;(n=getchar())!=0;){
            uint8_t bytes[20];
            assert(n>0 && n<=20 && fread(bytes,1,n,stdin)==unsigned(n));
            assert(box.push(req,bytes,n,at));
        }
        for(unsigned j=0;j<box.count;++j){
            auto& b=box.frames[j];
            auto used=history.each(b,[](uint32_t,uint32_t,float){return true;});
            auto row=b.record(boot,now,used);
            row.crc=ridebook::record_crc((const uint8_t*)&row,76);
            badge::history::Input e;
            assert(decoder.read(row,e) && e.kind==badge::history::Input::Rolling && !e.utc);
            assert(e.rolling.end==b.end && e.rolling.phoneEnd==b.phoneEnd && e.rolling.count==b.count);
            assert(!memcmp(e.rolling.scores,b.scores,b.count));
            assert(fwrite(&row,1,sizeof row,stdout)==sizeof row);
        }
    }
    assert(feof(stdin));
}
int main(int argc,char** argv){
    test();nearby();rolling();
    if(argc==2 && !strcmp(argv[1],"rolling")){rollingWire();return 0;}
    if(argc==2 && !strcmp(argv[1],"locks")){recordedLocks();return 0;}
    if(argc==1)return 0;
    if(!strcmp(argv[1],"bursts")){
        Request live=q;live.history=live.report=true;
        SignalQueue queue;SignalFrame frame{};Historical old;Reply reply;PhoneHistory seen;
        for(int n;(n=getchar())!=EOF;){
            uint8_t bytes[20];
            assert(n>0 && n<=20 && fread(bytes,1,n,stdin)==unsigned(n));
            bool dated=bytes[0]>=0x2a;
            if(dated){
                assert(SignalFrame::valid(live,bytes,n) && queue.push(bytes,n,90000) && queue.pop(frame));
                if(!old.take(frame))continue;
            }else{
                assert(reply.take(live,bytes,n,90000));
                if(!reply.complete)continue;
                assert(reply.reason==Acquired);
            }
            const Reply& obs=dated?old.fix:reply;
            assert(obs.position() && obs.lat==450000000 && obs.lon==-40000000);
            assert(seen.insert(obs) && !seen.insert(obs));
            badge::FlightRow row;row.kind=1;row.flags=64;row.motionQuality(obs.uncertainty);
            auto error=row.motionQuality();
            printf("%lld %u %u %u %u %u %u %.9g\n",(long long)obs.stamp(),unsigned(dated),
                   obs.age,unsigned(obs.speed),unsigned(obs.bearing),unsigned(error.speed),unsigned(error.bearing),obs.radius);
            reply={};
        }
        assert(!old.expected && !reply.utcMs);
        return 0;
    }
    if(!strcmp(argv[1],"quality")){
        Request live=q;live.history=live.report=true;
        uint8_t bytes[20]{},header[9]{};
        assert(live.read(bytes,false)==8 && live.read(header,true)==9 && header[8]==3 && !memcmp(bytes,header,8));
        auto get=[&](unsigned n){assert(fread(bytes,1,n,stdin)==n);return bytes;};
        Reply r;
        assert(r.take(live,get(20),20,1000) && !r.complete && r.reason==Acquired);
        assert(r.take(live,get(20),20,1010) && r.stamp()==1700000599946LL);
        assert(r.uncertainty.speed==field::MotionQuality::encode(7.25f));
        assert(r.uncertainty.bearing==field::MotionQuality::encode(90));
        SignalQueue queue;SignalFrame frame{};Historical history;
        for(unsigned n:{17,18}){
            assert(SignalFrame::valid(live,get(n),n));
            assert(queue.push(bytes,n,1100) && queue.pop(frame));
            assert(history.take(frame)==(n==18));
        }
        assert(history.fix.uncertainty.speed==1 && !history.fix.uncertainty.bearing);
        assert(history.fix.stamp()==1700000000123LL && history.fix.age==600123);
        r={};live.manual=true;
        assert(r.take(live,get(17),17,1200) && r.take(live,get(20),20,1210));
        assert(!r.uncertainty.speed && r.uncertainty.bearing==field::MotionQuality::encode(180));
        assert(getchar()==EOF);
        puts("Phone motion uncertainty: automatic, historical retry and manual passed");
        return 0;
    }
    if(!strcmp(argv[1],"phase")){
        Request live=q;live.history=true;
        SignalStream stream;
        for(unsigned j=0;j<4;++j){
            SignalFrame f{50000+j*20,{}};int n=getchar();
            assert(n>0 && n<=20 && fread(f.bytes,1,n,stdin)==unsigned(n));
            assert(SignalFrame::valid(live,f.bytes,n));
            assert(stream.take(f)==(j==3?SignalStream::Codes:SignalStream::None));
        }
        auto& e=stream.epoch;
        assert(getchar()==EOF && e.n==3 && e.at==10000 && e.utcMs==1700000000123LL);
        assert(e.rows[0].sv==4 && e.rows[0].txNs==(Code::NoTow|Code::Ambiguous|1820012));
        assert(e.rows[1].sv==28 && e.rows[1].txNs==(Code::Ambiguous|56004929894085LL));
        assert(e.rows[2].sv==32 && e.rows[2].txNs==56004929894001LL);
        puts("Retried mixed group: phase, coarse and complete GPS times preserved");
        return 0;
    }
    if(!strcmp(argv[1],"retry")){
        Request live=q;live.history=true;
        SignalStream stream;
        for(unsigned j=0;j<3;++j){
            SignalFrame f{10000+j*20,{}};int n=getchar();
            assert(n>0 && n<=20 && fread(f.bytes,1,n,stdin)==unsigned(n));
            assert(SignalFrame::valid(live,f.bytes,n));
            if(!j){
                assert(!SignalFrame::valid(q,f.bytes,n) && !SignalFrame::valid(live,f.bytes,n-1));
                auto wrong=live;++wrong.id;assert(!SignalFrame::valid(wrong,f.bytes,n));
                auto stale=f;put(stale.bytes+6,0x80000000u);
                assert(!SignalFrame::valid(live,stale.bytes,n));
            }
            assert(stream.take(f)==(j==2?SignalStream::Codes:SignalStream::None));
        }
        auto& e=stream.epoch;
        assert(e.utcMs==1700000000123LL && int32_t(e.at)==-611332);
        Request provider=live;provider.network=true;provider.forecast=true;
        uint8_t bytes[8];provider.bytes(bytes);assert(bytes[3]==247);
        Historical net;SignalFrame packet[2]{};
        for(unsigned j=0;j<2;++j){
            auto& w=packet[j];w.at=10000+j*20;int len=getchar();
            assert(len>0 && len<=20 && fread(w.bytes,1,len,stdin)==unsigned(len));
            assert(SignalFrame::valid(provider,w.bytes,len) && !SignalFrame::valid(live,w.bytes,len));
            assert(net.take(w)==bool(j));
        }
        assert(getchar()==EOF && net.network && net.cached && net.sample==30000);
        assert(net.fix.stamp()==1700000000123LL && int32_t(net.fix.tick())==-611332);
        assert(net.fix.lat==451234567 && net.fix.lon==-47654321 && net.fix.radius==350);
        assert(!net.take(packet[0]));
        packet[1].bytes[0]=0x2b;assert(!net.take(packet[1]));
        assert(e.n==2 && e.rows[0].sv==12 && e.rows[0].txNs==123456789012345LL);
        assert(e.rows[1].sv==24 && e.rows[1].txNs==123456787654321LL);
        PhoneHistory h;
        assert(h.currentTrip(10040-e.at,10040));
        h.resetTrip(100);assert(!h.currentTrip(10040-e.at,10040));
        h.resetTrip(e.at-5);assert(h.currentTrip(10040-e.at,10040));
        CodeHistory codes;assert(codes.gap(e.utcMs)<0);
        codes.applied(e.utcMs);
        assert(codes.gap(e.utcMs)==0 && codes.gap(e.utcMs-1000)==1);
        codes.applied(e.utcMs+2500);
        assert(codes.gap(e.utcMs)==0 && codes.gap(e.utcMs+2000)==.5f);
        puts("Retried pair: 621332 ms, original UTC and codes, new nonce, duplicate and trip checks passed");
        return 0;
    }
    if(!strcmp(argv[1],"outcomes")){
        Request live=q;live.history=live.report=true;
        for(int i=1;i<=Acquired;++i){
            uint8_t bytes[20];Reply r;
            assert(fread(bytes,1,18,stdin)==18 && r.take(live,bytes,18,10000));
            bool fix=i==LowBattery || i>=Cached;
            assert(r.complete!=fix && r.reason==i && r.detail==12);
            if(fix)assert(fread(bytes,1,20,stdin)==20 && r.take(live,bytes,20,10020));
            assert(r.complete && r.position()==fix);
        }
        assert(getchar()==EOF);
        puts("Automatic GPS outcomes: cached positions, refusals and acquisition passed");
        return 0;
    }
    if(!strcmp(argv[1],"check")){
        Request check{CheckCache,q.id,false,false,true,false,true};
        Historical h;
        for(int i=0;i<4;i++){
            SignalFrame f{10000+unsigned(i)*20,{}};int n=getchar();
            assert(n>0 && n<=20 && fread(f.bytes,1,n,stdin)==unsigned(n));
            assert(SignalFrame::valid(check,f.bytes,n) && h.take(f)==bool(i%2));
            if(i%2)assert(h.network==(i==3) && h.fix.stamp()==1700000000123LL && h.fix.age==600123);
        }
        uint8_t bytes[16];Reply r;
        assert(fread(bytes,1,16,stdin)==16 && getchar()==EOF && r.take(check,bytes,16,10100));
        assert(r.complete && r.checked==2 && !r.position());
        puts("Zero-GPS check: dated GPS, opt-in network and clock passed");
        return 0;
    }
    if(!strcmp(argv[1],"history")){
        Request live=q;live.history=true;
        Historical old;
        for(unsigned j=0;j<2;++j){
            SignalFrame f{10000+j*20,{}};int n=getchar();
            assert(n>0 && n<=20 && fread(f.bytes,1,n,stdin)==unsigned(n));
            assert(SignalFrame::valid(live,f.bytes,n) && old.take(f)==bool(j));
        }
        auto& r=old.fix;
        assert(getchar()==EOF && r.position() && r.stamp()==1700000000123LL);
        assert(r.age==600123 && r.ageAt(10100)==600223 && int32_t(r.tick())==-590123);
        assert(r.lat==451234567 && r.lon==-47654321 && r.radius==300 && r.speed==8333 && r.bearing==45);
        PhoneHistory h;assert(h.insert(r) && !h.insert(r));
        puts("Historical fix: 600123 ms, 300 m, 83.33 m/s; UTC and pre-boot tick preserved");
        return 0;
    }
    FILE* out=argc==3?fopen(argv[2],"wb"):nullptr;
    assert(argc!=3 || out);
    SignalStream stream;RangePanel panel;
    for(int n;(n=getchar())!=EOF;){
        SignalFrame f{};
        assert(n<=20 && fread(f.bytes,1,n,stdin)==unsigned(n));
        assert(SignalFrame::valid(q,f.bytes,n));
        auto event=stream.take(f);
        if(event==SignalStream::Orbit){
            auto& ch=stream.nav.channels[stream.sv-1];
            auto frame=badge::ReceiverAid::live(ch,stream.sv);
            assert(frame.intact() && frame.sv()==stream.sv);
            Orbit injected;frame.decode(injected);
            for(double dt:{-2400.,0.,2400.}){
                double a,b,tx=ch.active.toe+dt;
                XYZ x=ch.active.transmit(tx,a),y=injected.transmit(tx,b);
                assert((x-y).norm()<1.e-6 && fabs(a-b)<1.e-6);
            }
        }
        if(out && (event==SignalStream::Orbit || event==SignalStream::Broadcast)){
            auto r=stream.broadcast(f,99,q.id,event);
            r.crc=ridebook::record_crc(reinterpret_cast<uint8_t*>(&r),offsetof(badge::FlightRow,crc));
            assert(fwrite(&r,sizeof r,1,out)==1);
        }
        if(event!=SignalStream::Codes)continue;
        auto& e=stream.epoch;
        if(!panel.prepare(e,stream.nav))continue;
        printf("%lld %u",static_cast<long long>(e.utcMs),panel.n);
        for(unsigned i=0;i<e.n;++i){
            auto& m=e.rows[i];
            auto& orbit=stream.nav.channels[m.sv-1].active;
            double tx=m.txNs*1.e-9,clock;
            int w=int(((e.utcMs-EpochMs+18000)*1000000-m.txNs+WeekNs/2)/WeekNs);
            if(!orbit.valid(w,tx))continue;
            auto p=orbit.transmit(tx,clock);
            printf(" %u %.9f %.9f %.9f %.9f",m.sv,p.x,p.y,p.z,clock);
        }
        puts("");
    }
    if(out)assert(fclose(out)==0);
}
