// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/phone_forecast.h"
#include "../firmware/atlas_pro/src/receiver_aid.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace badge::phone;
using namespace ridebook::pixel;
using Aid=badge::ReceiverAid;
static constexpr Request q{Locate,0x10203040,false,true,true,true};

static void backupClock(){
    using W=badge::ReceiverTime;
    W::Budget budget;
    W w;
    // The badge calendar crosses midnight. The receiver trails it by
    // 18 h 28 min. Time of day alone gives the equivalent positive skew.
    constexpr int64_t midnight=1797465600000LL;
    auto read=[&](uint32_t t,int skew=-66490000,bool lock=false,bool trusted=true){
        auto at=uint32_t(UINT32_MAX-4500+t);
        auto utc=midnight-1500+t;
        return w.check(budget,at+40,utc+40,at,uint32_t((utc+skew)%86400000),
                       lock,!lock,false,[=](){return trusted;});
    };
    for(int t=0;t<5000;t+=1000)assert(read(t,-1000)==W::None);
    assert(read(5000)==W::None);
    for(int i=0;i<20;++i)assert(read(5000)==W::None);
    assert(read(6000)==W::None && read(7000)==W::Seed && w.skew==19910000);
    assert(read(8000,-500)==W::Verified && !budget.used);
    w={};
    for(int t=0;t<20000;t+=1000)assert(read(t,-66490000,false,false)!=W::Seed);
    assert(w.done && !budget.used);
    w={};
    assert(read(0)==W::None && read(1000)==W::None && read(2000)==W::Seed);
    assert(read(3000,0,true)==W::None && w.done && !budget.used);
    w={};
    for(int t=0;t<=30000;t+=1000){
        auto expected=t==2000 || t==10000?W::Seed:t==8000?W::Hot:t==16000?W::Failed:W::None;
        assert(read(t)==expected);
    }
    assert(w.done && budget.used);
    w={};
    for(int t=40000;t<=50000;t+=1000){
        assert(read(t)!=W::Hot);
    }
    assert(w.done && budget.take(160000));
    // Endurance can start a hot search itself. Seed it at most once.
    w={};
    for(uint32_t t=1000;t<=10000;t+=1000){
        auto a=w.check(budget,t,midnight+t,t,t+180000,false,true,true,[]{return true;});
        assert(a==(t==3000?W::Seed:t==9000?W::Failed:W::None));
    }
}

static void exercise(const ForecastPage& p){
    const int64_t utc=p.reference;
    assert(p.intact() && !p.covers(utc+604800) && !p.covers(utc+7201));
    Orbits nav;nav.forecast=p;
    assert(nav.ready(utc*1000)==unsigned(__builtin_popcount(p.mask)));
    // Recover a pair with no broadcast subframes, including at a week boundary.
    Epoch e;e.utcMs=utc*1000+1000;
    if(!p.covers(utc+1))return;
    auto truth=ecef(43.7,7.26,20);
    for(unsigned i=0;i<32;++i)if(p.contains(i+1)){
        Orbit o;p.records[i].decode(o);
        double tx=o.toe+.925,clock=0;
        for(int k=0;k<4;++k){
            auto sat=o.transmit(tx,clock);
            tx=o.toe+1-(geometric(truth,sat)-clock)/C;
        }
        e.rows[e.n++]={llround(tx*1e9),0,3,35,0,0,i+1};
    }
    RangePanel panel;
    assert(e.n>=2 && panel.prepare(e,nav) && panel.predictions==e.n && panel.cost(truth)<.01);
    auto other=ecef(43.756,7.26,20);
    auto loss=panel.cost(other);
    assert(loss>1);
    panel.noise.forecastScale=250;
    assert(panel.prepare(e,nav) && panel.cost(other)<loss);
    assert(panel.noise.forecastSigma(3,1)>panel.noise.forecastSigma(0,1));
    assert(panel.noise.forecastSigma(3,6)>panel.noise.forecastSigma(3,1));
    auto i=e.rows[0].sv-1;
    p.records[i].decode(nav.channels[i].active);
    assert(panel.prepare(e,nav) && panel.predictions==e.n-1);
    nav.channels[i].active={};nav.channels[i].unhealthy=true;
    assert(panel.prepare(e,nav) && panel.n==e.n-1);
    nav.channels[i].unhealthy=false;
    e.utcMs+=604800000;assert(!panel.prepare(e,nav));

    Aid injector;unsigned writes=0,records=0;
    auto out=[&](const uint8_t* d,unsigned n){
        ++writes;
        if(n==66){
            assert(writes==1 && d[4]==11 && d[5]==1 && d[61]==0x23);
            assert(u16(d+58)==(utc-PredictedGps::Origin)/604800);
            double t;memcpy(&t,d+30,8);assert(t==(utc-PredictedGps::Origin)%604800);
            uint32_t sum=0;for(unsigned i=2;i<62;i+=4)sum+=u32(d+i);
            assert(sum==u32(d+62));
        }else{
            assert(n==82 && d[74] && d[74]<=32);
            assert(!memcmp(p.records[d[74]-1].bytes,d,n));++records;
        }
    };
    Aid::Hint h{43.7,7.26,500};
    injector.tick(nav,1000,utc*1000,h,false,out);assert(!writes);
    for(unsigned t=1200;t<3100;t+=10)injector.tick(nav,t,utc*1000,h,false,out);
    assert(records==e.n && writes==records+1 && !injector.sending());
    injector={};injector.tick(nav,2500,utc*1000,h,true,out);assert(writes==records+1);
    injector.tick(nav,2550,utc*1000,h,false,out);assert(writes==records+1);
    injector.tick(nav,2600,(utc+7201)*1000,h,false,out);assert(writes==records+1);
    uint8_t init[66];assert(!Aid::initial(init,utc*1000,{}));assert(init[61]==2);
    injector={};
    unsigned hints=0,withPosition=0,ephemerides=0;
    auto count=[&](const uint8_t* d,unsigned n){
        if(n==66){++hints;withPosition+=d[61]&1;}
        else{assert(n==82);++ephemerides;}
    };
    for(unsigned t=1200;t<3100;t+=10)injector.tick(nav,t,utc*1000,{},false,count);
    assert(hints==1 && withPosition==0 && ephemerides==e.n);
    for(unsigned t=3100;t<5000;t+=10)injector.tick(nav,t,utc*1000,h,false,count);
    assert(hints==2 && withPosition==1 && ephemerides==e.n && !injector.sending());

    unsigned restarts=0;
    auto restart=[&](const char* command){
        assert(!strcmp(command,"$PCAS10,0*1C\r\n"));++restarts;return true;
    };
    injector={};injector.powered=UINT32_MAX-100;injector.hotPending=true;
    injector.hot(48,false,true,restart);injector.hot(50,false,false,restart);assert(!restarts);
    injector.hot(60,false,true,restart);injector.hot(500,false,true,restart);
    assert(restarts==1 && injector.hotSent && !injector.hotPending);
    injector.tick(nav,14898,utc*1000,h,false,count);assert(hints==2);
    injector.tick(nav,14899,utc*1000,h,false,count);assert(hints==3 && withPosition==2);
    injector.tick(nav,15198,utc*1000,h,false,count);assert(ephemerides==e.n);
    injector.tick(nav,15199,utc*1000,h,false,count);assert(ephemerides==e.n+1);
    injector.tick(nav,15224,utc*1000,h,true,count);assert(!injector.sending());
    for(unsigned mode=0;mode<2;++mode){
        injector={};injector.hotPending=true;
        injector.hot(mode?1200:200,!mode,true,restart);
        assert(!injector.hotPending && !injector.hotSent && restarts==1);
    }
}
int main(){
    backupClock();
    uint8_t request[8];q.bytes(request);assert(request[3]==(128|64|23) && request[2]==25);
    Request sync=q;sync.kind=Sync;sync.raw=false;sync.bytes(request);assert(request[2]==0 && request[3]==23);
    ForecastPage last;unsigned records=0;
    for(unsigned slot=0;slot<84;++slot){
        ForecastPage page;
        for(unsigned mode=0;mode<3;++mode){
            ForecastInbox inbox;inbox.reset();
            std::vector<std::vector<uint8_t>> writes;
            while(true){
                int size=getchar();assert(size>=0 && size<=169);if(!size)break;
                auto& row=writes.emplace_back(size);
                assert(fread(row.data(),1,size,stdin)==unsigned(size));
            }
            assert(writes.size()>1);
            auto put=[&](unsigned i){return inbox.write(q,writes[i].data(),writes[i].size());};
            auto& header=writes.front();
            auto wrong=q;wrong.id++;assert(!inbox.write(wrong,header.data(),header.size()));
            wrong=q;wrong.forecast=false;assert(!inbox.write(wrong,header.data(),header.size()));
            ForecastPage got=last;
            if(!mode){
                assert(put(0) && !put(2));inbox.reset();
                assert(put(0) && put(1));inbox.reset();assert(!put(2));
            }
            assert(put(0));writes[1][10]^=1;
            for(unsigned j=1;j<writes.size() && put(j);++j){}
            assert(!inbox.publish(got) && got.reference==last.reference);
            inbox.reset();writes[1][10]^=1;
            for(unsigned j=0;j<writes.size();++j){assert(!inbox.publish(got));assert(put(j));}
            assert(inbox.publish(got) && !inbox.publish(got) && !put(0));
            assert(got.reference==u32(header.data()+9));
            if(mode)assert(!memcmp(&got,&page,sizeof page));else page=got;
        }
        if(slot)assert(page.reference==last.reference+7200);
        exercise(page);last=page;records+=__builtin_popcount(page.mask);
    }
    assert(getchar()==EOF);
    printf("%u records, 84 slots, 3 MTUs: atomic transfer, common-clock range pairs and UART frames passed\n",records);
}
