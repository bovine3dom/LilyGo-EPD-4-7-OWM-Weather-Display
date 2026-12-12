// SPDX-License-Identifier: GPL-3.0-only
// Replay the receiver and joint estimator against the exact flash pack, on a host CPU.
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../tools/ridebook/rail_fusion.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>
using namespace ridebook;
using Bytes=std::vector<uint8_t>;
static Bytes bytes(const char* p){std::ifstream f(p,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
static void observations(){
    constexpr auto start=UINT32_MAX-9000;
    for(int seen:{0,1,7}){
        RailRadio view;
        for(int t=0;t<=10;t+=5){
            auto ms=start+t*1000;
            view.sample(ms,0,1,7,seen,seen,0);
            if(t<10)assert(view.sky(ms)==SkyState::Unavailable);
        }
        auto kind=seen==0?SkyState::Dark:seen==1?SkyState::Signals:SkyState::Strong;
        assert(view.sky(start+10000)==kind && !view.inside());
        assert(view.consistent(start+10000,1,7,seen,seen,0));
        assert(!view.consistent(start+10000,1,7,seen?0:1,seen?0:1,0));
        assert(!view.consistent(start+10000,0,-1,-1,-1,-1));
        assert(view.sky(start+17000)==SkyState::Unavailable);
        view.sample(start+15000,0,0,-1,-1,-1,-1);
        assert(view.sky(start+15000)==SkyState::Unavailable);
    }
    for(bool bright:{false,true}){
        RailRadio exit;
        for(int t=0;t<=20;t+=5)exit.sample(start+t*1000,0,3,17,t<10?5:0,t<10?3:0,0);
        if(bright)exit.sample(start+25000,0,3,17,5,3,0);
        assert(exit.inside() && !exit.reacquired(start+26000,1) && !exit.reacquired(start+38000,0));
        assert(exit.reacquired(start+26000,0) && !exit.reacquired(start+27000,0));
        assert(!exit.inside() && exit.pairs()==1 && exit.event(0).exit-start==(bright?22500u:23000u));
        for(unsigned t=30;t<=60;t+=5)exit.sample(start+t*1000,0,3,17,5,3,0);
        assert(exit.count()==1 && exit.event(0).complete);
    }
    for(int interrupt=0;interrupt<=6;++interrupt){
        RailRadio radio;
        for(unsigned t=0;t<=75;t+=5){
            if(t==35 && interrupt==2)radio.interrupt();
            if(t>=30 && t<=45 && interrupt==3)continue;
            bool low=interrupt==5 || (t>=15 && t<55);
            radio.sample(start+t*1000,t>=35 && interrupt==6?1:0,t==35 && interrupt==1?0:3,17,
                         low?0:6,low?0:3,t==35 && interrupt==4?-1:0);
            if(!interrupt && t==30)assert(radio.inside() && !radio.pairs());
            if(!interrupt && t>=15 && t<70)assert(radio.sky(start+t*1000)==SkyState::Unavailable);
            assert(!radio.sample(start+t*1000,radio.line(),3,17,0,0,0));
        }
        if(interrupt)assert(!radio.count());
        else{
            assert(radio.pairs()==1 && !radio.inside());
            auto& fade=radio.event(0);
            assert(fade.zero==8 && fade.entry-start==12500 && fade.exit-fade.entry==40000);
            radio.sample(start+700000,0,3,17,4,3,0);assert(!radio.count());
        }
    }
}
// Timetable-only departure from Luzern on the Arth-Goldau branch. Simulate
// a late traversal of the first long tunnel, then drop the UART instead.
static void rigi(const Timetable& tt,const RailPortals& map,int line){
    RunKey key;
    for(int i=0;*tt.label(i);++i)if(!strcmp(tt.label(i),"VAE 2039") && tt.plan({i,20261212}).n)key={i,20261212};
    auto q=tt.plan(key);assert(q.n>=3 && q.clock(q.dep(0))==19*3600+39*60);
    auto bore=map.at(line,3800);
    assert(bore.kind==RailPortals::Bore && bore.hi-bore.lo>2000 && bore.hi-bore.lo<2200);
    StationHint h;h.key=key;h.line=line;h.end=q.n-1;h.delay=DelayBand::choose(0);
    h.observed=q.dep(0);h.at=UINT32_MAX-40000;h.utcMs=q.dep(0)*1000;
    auto pulse=[&](float chain){
        double seconds=45+(q.arr(1)-q.dep(0))*chain/q.stop(1).chain;
        return unsigned(std::lround(seconds/5))*5;
    };
    unsigned start=pulse(bore.lo),end=pulse(bore.hi);
    for(bool missing:{false,true}){
        RideSession s;s.pin(key,h);RailFusion bank;RailRadio radio;
        for(unsigned t=start-30;t<=end+5;t+=5){
            auto now=h.at+t*1000;bool low=t>=start && t<end;
            if(radio.sample(now,line,low && missing?0:1,15,low?0:6,low?0:3,0))
                bank.condition(tt,s,{},now,radio,map);
            if(t!=start+35 && t!=end+5)continue;
            auto e=bank.at(tt,s,{},now);auto d=bank.current(tt,s,{},now);
            assert(e.scheduleOnly && d && d->n==1 && e.point.chain==d->median());
            assert(!s.started && !s.events.n && !s.meter.visit_count && s.service.candidates==1);
            printf("VAE 2039 at +%u s (%s): median %.0f m, delay %+d s, %u tunnel fit.\n",t,
                   missing?"missing reports":"zero signals",e.point.chain,e.point.delay,e.fades);
            if(missing)assert(!radio.count() && !e.fades && !e.shift && e.point.delay==0);
            else{
                assert(radio.inside()==low && e.fades==1 && e.shift>15 && e.shift<75);
                if(!low)assert(radio.pairs()==1 && e.point.chain<q.stop(1).chain-250);
            }
        }
    }
}
// Independent uniform-speed clock to generate the test observations only.
struct RFClock {
    const RunPlan& q;int dir;
    explicit RFClock(const RunPlan& plan):q(plan),dir(q.n>=2 && q.stop(q.n-1).chain>q.stop(0).chain?1:-1){}
    float arr(unsigned i)const{return float(q.arr(i)-q.start);}float dep(unsigned i)const{return float(q.dep(i)-q.start);}
    bool exact()const{if(q.n<2 || q.typical)return false;for(unsigned i=0;i<q.n;++i){
        if((q.flags(i)&1) || (i && (arr(i)<=dep(i-1) || dir*(q.stop(i).chain-q.stop(i-1).chain)<=0)))return false;}return true;}
    struct Band {float lo=0,hi=-1;};
    Band time(float s)const{for(unsigned i=0;i<q.n;++i){auto at=q.stop(i).chain;
        if(fabsf(at-s)<.01f)return {arr(i),dep(i)};
        if(i && dir*(s-q.stop(i-1).chain)>0 && dir*(at-s)>0){float u=(s-q.stop(i-1).chain)/(at-q.stop(i-1).chain);
            float t=dep(i-1)+u*(arr(i)-dep(i-1));return {t,t};}}
        return {};}
    float chain(float t)const{if(t<arr(0))return -1;for(unsigned i=0;i<q.n;++i){
        if(t<=dep(i))return q.stop(i).chain;
        if(i+1<q.n && t<arr(i+1)){float u=(t-dep(i))/(arr(i+1)-dep(i));return q.stop(i).chain+u*(q.stop(i+1).chain-q.stop(i).chain);}}
        return -1;}
};

struct Result {unsigned count,pairs;RunKey vote,target;};
static Result scenario(badge::FieldTrips& fields,const RailPortals& map,int line,Timetable& tt,const char* name,unsigned leg){
    constexpr unsigned date=20261213;RunKey target;RunPlan q;for(int i=0;*tt.label(i);++i){auto run=tt.plan({i,date});
        if(run.n>leg+1 && std::string(tt.label(i))==name){target={i,date};q=run;break;}}
    assert(q.n);RFClock sim(q);float start=q.stop(leg).chain;
    float chain=start+sim.dir*std::min(900.f,.5f*fabsf(q.stop(leg+1).chain-start));float at=sim.time(chain).lo;
    TunnelAnchor a{{uint32_t(q.start+lroundf(at)+165),chain,sim.dir,0},1000,0,0,20};
    auto pose=fields.pose(line,chain,sim.dir,20,field::Tracked);
    auto pos=fields.on(line,pose.p,pose.d,20,0);assert(pos.line==line && fabsf(pos.loc.s-chain)<3);
    // Only the generator sees the target's name. Real firmware candidate search starts with a single measured GPS epoch.
    RideSession s;s.fix(tt,a.at,a.fix.utc,72,pos.loc.s,pose.p.x,pose.p.y,6,pos.loc.dir,true);
    auto gps=s.choices(tt,a.at,{},target);assert(gps.includes);std::vector<std::pair<float,float>> bores,rf;
    for(unsigned j=1;j+1<map.count(line);++j){auto seg=map.span(line,j);
        if(seg.kind!=RailPortals::Bore || map.span(line,j-1).kind!=RailPortals::Open || map.span(line,j+1).kind!=RailPortals::Open)continue;
        auto p=sim.time(sim.dir>0?seg.lo:seg.hi),r=sim.time(sim.dir>0?seg.hi:seg.lo);
        if(p.hi>=p.lo && r.hi>=r.lo)bores.emplace_back(p.lo-at,r.hi-at);}
    std::sort(bores.begin(),bores.end());
    for(unsigned i=0;i<bores.size();++i){auto b=bores[i];if(b.first<45 || b.second-b.first<38 || (!rf.empty() && b.first-rf.back().second<40) || i%4==3)continue;
        int jitter=int(i*17%27)-13;rf.emplace_back(b.first+jitter,b.second+jitter+int(i*5%17)-8);if(rf.size()==5)break;}
    assert(rf.size()>=2);RailRadio radio;unsigned now=a.at;
    auto before=s.service.candidates;unsigned caught=0;
    for(int t=int(rf[0].first)-40;t<=int(rf.back().second)+50;t+=5){bool low=false;for(auto p:rf)low|=p.first<=t && t<p.second;
        now=a.at+t*1000;
        if(radio.sample(now,line,3,17,low?0:6,low?0:3,0)){
            RailFusion::condition(tt,s,a,now,radio,map);
            if(auto p=s.joint.find(target);p && p->fades)++caught;
        }
    }
    assert(caught && s.events.n==0 && s.meter.visit_count==0 && s.reference().run<0);
    auto v=s.displayTrain();auto list=s.choices(tt,now);
    assert(s.service.candidates==before && sameRun(v,list.service.guess));
    assert(sameRun(v,target) && sameRun(list.items[0].key,v));
    assert(s.useTrain(tt,target,now));assert(sameRun(s.displayTrain(),target));
    auto pinned=RailFusion{}.at(tt,s,a,now);assert(pinned.point.ok);
    std::printf("Embedded %s after %s: %u dated trains, %zu synthetic fades, %u supported updates, leader %s.\n",name,tt.name(q.stop(leg).id),before,rf.size(),caught,v.run<0?"none":tt.label(v.run));
    return {before,radio.pairs(),v,target};
}
int main(int argc,char** argv){observations();if(argc==2 && !std::strcmp(argv[1],"--receiver")){
    RailRadio d;unsigned t,groups;int n,cn,g,q;
    while(std::scanf("%u %u %d %d %d %d",&t,&groups,&n,&cn,&g,&q)==6){
        bool pending=d.inside();
        if(d.sample(t,0,groups,n,cn,g,q) && pending && !d.inside() && d.pairs()){
            auto& f=d.event(d.pairs()-1);std::printf("%u %u\n",f.entry,f.exit);}}
    return 0;}
    assert(argc==4);auto book=bytes(argv[1]),graph=bytes(argv[2]),blob=bytes(argv[3]);badge::FieldTrips fields;assert(fields.begin(book.data(),book.size()));
    RailPortals map;auto a=record_crc(book.data(),book.size()),b=record_crc(graph.data(),graph.size());
    assert(!map.open(blob.data(),blob.size()-1,a,b,fields.count()) && !map.open(blob.data(),blob.size(),a^1,b,fields.count()));
    assert(map.open(blob.data(),blob.size(),a,b,fields.count()) && map.count(-1)==0);
    assert(map.at(-1,500).kind==RailPortals::Unknown && map.at(0,NAN).kind==RailPortals::Unknown);
    unsigned scenarios=0;for(unsigned j=0;j<fields.count();++j){
        for(unsigned k=0;k<map.count(j);++k){auto s=map.span(j,k);assert(map.at(j,s.lo).hi==s.hi && map.at(j,(s.lo+s.hi)/2).kind==s.kind);}
        assert(map.at(j,map.span(j,map.count(j)-1).hi).kind==RailPortals::Unknown);
        Timetable tt;assert(fields.open(j,tt,nullptr,0));
        if(std::string(fields.title(j))=="Rigi")rigi(tt,map,j);
        if(std::string(fields.title(j))=="Ponente"){scenario(fields,map,j,tt,"IC 633",1);++scenarios;}
        if(std::string(fields.title(j))=="Cote dAzur"){
            scenario(fields,map,j,tt,"C13 881207",0);scenario(fields,map,j,tt,"C13 881207",1);scenarios+=2;}}
    assert(scenarios==3);std::printf("%zu bytes of receiver history.\n",sizeof(RailRadio));}
