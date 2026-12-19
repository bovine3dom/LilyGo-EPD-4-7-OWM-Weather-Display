// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/rail_fusion.hpp"
#include <cassert>
#include <vector>
#include <iostream>
#include <iomanip>
using namespace ridebook;
using Bytes=std::vector<uint8_t>;
static constexpr unsigned start=8+392*4;
static void word(Bytes& b,size_t at,uint32_t x){
    for(int i=0;i<4;++i)b[at+i]=uint8_t(x>>(8*i));
}
static Bytes packed(){
    Bytes b(start);std::memcpy(b.data(),"DP01",4);b[6]=1;
    auto bin=[&](int tick){
        b.insert(b.end(),{uint8_t(tick),uint8_t(tick>>8),255,0,0,0,0});
        word(b,b.size()-4,1000);
    };
    for(int i=0;i<391;++i){
        word(b,8+4*i,b.size()-start);
        if(!i)bin(0);
        // Ten minute run, three minutes late. After another two
        // minutes lost, recover two. With missing history, lose one.
        if(i==55+(3*8+3)*7+4)bin(-4);
        if(i==55+(3*8+3)*7+6)bin(2);
    }
    word(b,8+391*4,b.size()-start);return b;
}
static void parse(){
    DarwinTable table;
    auto b=packed();
    auto load=[&](){return table.load(b.data(),b.size(),DarwinTable::Arrival);};
    assert(load() && table.ready());
    assert(!table.load(b.data(),b.size(),DarwinTable::Pass) && !table.ready());
    b[6]=5;assert(!load());b=packed();
    word(b,12,b.size());assert(!load());b=packed();
    word(b,12,5);assert(!load());b=packed();
    word(b,start+3,0);assert(!load());b=packed();
    word(b,12,14);word(b,16,14); // descending entries in one histogram
    assert(!load());b=packed();
    b.pop_back();assert(!load());
    // Two close, equal peaks: one minute of jitter would reverse the
    // order of neighbouring quantiles on the working half-minute clock.
    b=packed();b[4]=1;
    b.insert(b.begin()+start+7,7,0);
    word(b,start+7,1|(255u<<16));
    word(b,start+10,1000);
    for(unsigned i=1;i<=391;++i)word(b,8+4*i,u32(b.data()+8+4*i)+7);
    assert(table.load(b.data(),b.size(),DarwinTable::Pass));
    float prev=INFINITY;
    for(int i=0;i<=MotionLaw::Cells;++i){
        float v=table.change(60,0,0,MotionLaw::z(i));
        assert(v<prev);prev=v;
    }
}
static void projection(){
    for(float delay:{.5f,30.f,150.f,300.f})for(float rank:{0.f,.1f,.6f,1.f}){
        RunningRestriction stop;
        assert(stop.fit(700,delay,30,.28f,rank));
        float last=0,speed=30;
        for(float t=0;t<=700+delay;t+=.25f){
            auto a=stop.at(t);
            assert(a.progress>=last-.001f && a.rate>=0 && a.rate<=1);
            assert(fabsf(speed-30*a.rate)<=.28f*.25f+.001f);
            last=a.progress;speed=a.rate*30;
        }
        assert(fabsf(last-700)<.001f && fabsf(speed-30)<.001f);
        if(delay>=150)assert(stop.at(stop.start+stop.ramp+10).rate==0);
    }
    RunningRestriction shortRun;
    assert(!shortRun.fit(5,15,40,.28f,.5f));
    auto bytes=packed();
    DarwinTable table;
    assert(table.load(bytes.data(),bytes.size(),DarwinTable::Arrival));
    DarwinPrior timing{&table,nullptr,.35f};
    float quick=table.change(600,180,120,0),slow=table.change(600,180,NAN,0);
    // One thousand matching reports and two hundred at zero.
    assert(fabsf(quick+114)<.01f && fabsf(slow-54)<.01f);
    assert(fabsf(table.change(600,180,90,0)-quick*.5f)<.01f);
    assert(fabsf(table.change(600,150,120,0)-quick*.5f)<.01f);
    float prev=INFINITY;
    for(int i=0;i<=MotionLaw::Cells;++i){
        float z=MotionLaw::z(i),s=table.change(600,180,120,z);
        assert(s<prev);prev=s;
    }
    assert(timing.rate(1,600,180,120,0)>1 && timing.rate(1,600,180,NAN,0)<1);
    auto missing=timing;missing.history=false;
    assert(missing.rate(1,600,180,120,0)==1 && timing.rate(1,600,180,NAN,0,true)==1);
    auto adjusted=timing;adjusted.effect=DarwinPrior::Relative;
    assert(adjusted.rate(.7f,600,180,120,0)>.7f);
    assert(adjusted.rate(.7f,600,180,NAN,0)<.7f);
    assert(adjusted.rate(.7f,600,180,120,2,true)==.7f);
    adjusted.effect=DarwinPrior::Increment;
    assert(adjusted.rate(.7f,600,180,120,2,true)>.7f);
    auto neutral=timing;neutral.weight=0;
    assert(neutral.rate(1.2f,600,180,120,0)==1.2f);
    bytes[4]=1;
    DarwinTable pass;
    assert(pass.load(bytes.data(),bytes.size(),DarwinTable::Pass));
    auto mid=timing;mid.pass=&pass;mid.passShare=1;
    assert(mid.rate(1,1200,180,120,0)>1 && timing.rate(1,1200,180,120,0)==1);

    Anchor stations[]={{10,0,0,0},{11,6000,0,0},{12,12000,0,0},{13,18000,0,0},{14,24000,0,0}};
    DatedCall calls[]={{1000,1000,0,"A"},{1540,1600,0,"B"},{1900,1900,2,"P"},
                      {2200,2260,0,"C"},{2560,2560,0,"D"}};
    RunPlan q;q.dated=calls;q.stations=stations;q.n=5;
    Evidence ev;
    assert(ev.add({10,1060,true}) && ev.add({11,1780,true}));
    RunProgress cursor{&timing,&ev};
    assert(cursor.rate(q,2,1920,1,0,false)==timing.rate(1,600,180,120,0));
    assert(cursor.previous==180 && cursor.last==1);
    // Future reports must not leak into a replay. Time a departure
    // under the running clock, and preserve the original journal.
    assert((RunProgress{&timing,&ev}.rate(q,1,1700,1,0,false)==1));
    assert((RunProgress{&timing,&ev}.rate(q,1,1700,1,180,true)>1));
    assert(ev.n==2);
    TunnelAnchor a;a.fix={1810,6600,1};a.mps=20;
    auto project=[&](const DarwinPrior* p,uint32_t ms,CallTimes* out=nullptr){
        return forecastPhase(q,a,ms,180,NAN,1,false,0,nullptr,1,false,false,{},-1,nullptr,NAN,{},{},out,{p,&ev});
    };
    auto initial=project(&timing,0);
    assert(initial.ok && initial.speed==20 && initial.chain==6600);
    auto position=project(&timing,240000),base=project(nullptr,240000);
    assert(position.ok && base.ok && position.chain>base.chain && project(&neutral,240000).chain==base.chain);
    CallTimes times[5]{};
    project(&timing,0,times);
    assert(times[2].arrival==0 && times[3].arrival==q.arr(3)+initial.delay && times[3].departure>=q.dep(3));
    assert(times[4].arrival>times[3].departure);
    // A fast sampled path must still wait for departure.
    a.fix={1550,6000,1};a.mps=0;a.station=11;
    auto held=forecastPhase(q,a,49000,0,NAN,1,true,0,nullptr,1,true,false,{},-1,nullptr,NAN,{},{},nullptr,{&timing,&ev,2});
    assert(held.ok && held.platform && held.atStation==11 && held.chain==6000);
}
// Emit the badge's actual 25 quantiles for the held-day clock check.
static void exportKnots(){
    Bytes b{std::istreambuf_iterator<char>(std::cin),{}};
    DarwinTable table;
    assert(b.size()>=8 && u16(b.data()+4)<=1);
    assert(table.load(b.data(),b.size(),DarwinTable::Event(u16(b.data()+4))));
    std::cout<<std::setprecision(9);
    for(int i=0;i<=MotionLaw::Cells;++i)std::cout<<MotionLaw::normal(i)<<' ';
    std::cout<<'\n';
    for(float duration:{1,3,5,10,15,30})for(float late:{-1,0,1,3,5,10,15,30}){
        for(float recent:{-2.f,-1.f,0.f,1.f,2.f,5.f,NAN,INFINITY}){
            std::cout<<duration<<' '<<late<<' '<<recent;
            for(int i=0;i<=MotionLaw::Cells;++i){
                auto z=MotionLaw::z(MotionLaw::Cells-i);
                std::cout<<' '<<table.change(60*duration,60*late,60*recent,z,!std::isinf(recent))/60;
            }
            std::cout<<'\n';
        }
    }
}
int main(int argc,char** argv){
    parse();projection();
    if(argc>1){assert(argc==2 && !strcmp(argv[1],"--knots"));exportKnots();}
}
