// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/phone_signals.h"
#include <cassert>
#include <cstdio>
using namespace ridebook::pixel;
using namespace badge::phone;
static constexpr int week=2300,tow=32000;
static constexpr int64_t stamp=EpochMs+(week*604800LL+tow-18)*1000;
static constexpr Request q{Locate,0xabcd1234,false,true,true};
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
        w[4]=38;w[2]=sv*20;w[9]=issue<<16;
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
static void test(){
    uint8_t b[8];q.bytes(b);assert(b[2]==15 && b[3]==249);
    Request seed=q;seed.seed=true;seed.bytes(b);
    assert(b[1]==Sync && b[2]==60 && b[3]==249);
    assert(q.timeout(11100,0,0,false)==12000 && q.timeout(12000,0,11000,true)==81000);
    auto f=frame(0x20,1);
    assert(SignalFrame::valid(q,f.bytes,20) && !SignalFrame::valid(q,f.bytes,19));
    assert(!SignalFrame::valid({Sync,q.id,false,true},f.bytes,20));
    assert(!SignalFrame::valid({Locate,q.id+1,false,true},f.bytes,20));
    assert(!SignalFrame::valid({Locate,q.id},f.bytes,20));
    SignalStream s;
    assert(s.due(1234,stamp));
    // A disconnect after two packets leaves a fragment, not a broadcast.
    s.take(frame(0x20,1));s.take(frame(0x21,1));s.begin();
    assert(s.take(frame(0x22,1))==SignalStream::None);
    s.take(frame(0x29));assert(!s.due(3601233,stamp) && s.due(3601234,stamp));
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
    assert(!s.due(3601234,stamp) && s.due(3601234,stamp+3601000));
    auto o=nav.channels[0].active;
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
    for(unsigned i=0;i<4;++i){e.rows[i].rate=100*i;e.rows[i].rateSigma=1;}
    assert(panel.prepare(e,nav));double cost=panel.cost(truth);
    for(auto& row:e.rows)row.rate-=67;
    assert(panel.prepare(e,nav) && fabs(cost-panel.cost(truth))<1e-8);
    assert(panel.noise.weight(.5f)<panel.noise.weight(10) && panel.noise.weight(10)<panel.noise.weight(-1));
    e.utcMs+=100000;assert(!panel.prepare(e,nav));
    assert(!send(s,3,1,7,1) && nav.ready(stamp)==3);
    SignalQueue queue;queue.reset();
    for(unsigned i=0;i<130;++i)queue.push(f.bytes,20,i);
    assert(queue.losses==2);
    for(unsigned i=0;i<128;++i)assert(queue.pop(f) && f.at==i);
    assert(!queue.pop(f));
}
int main(int argc,char** argv){
    test();
    if(argc==1)return 0;
    FILE* out=argc==3?fopen(argv[2],"wb"):nullptr;
    assert(argc!=3 || out);
    SignalStream stream;RangePanel panel;
    for(int n;(n=getchar())!=EOF;){
        SignalFrame f{};
        assert(n<=20 && fread(f.bytes,1,n,stdin)==unsigned(n));
        assert(SignalFrame::valid(q,f.bytes,n));
        auto event=stream.take(f);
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
