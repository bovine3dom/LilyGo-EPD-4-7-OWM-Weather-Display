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
static void portals(){
    // Two short tunnels separated by 40 m of open track. The final
    // span is uncharted. Use the same binary reader as the device.
    Bytes blob{'R','F','0','1',0,0,0,0,1,0,0,0,2,0,0,0,1,0,0,0,6,0};
    auto append=[&](float end,unsigned kind){
        auto p=reinterpret_cast<const uint8_t*>(&end);
        blob.insert(blob.end(),p,p+4);blob.push_back(kind);
    };
    append(1000,1);append(1200,2);append(1240,1);append(1440,2);append(1700,1);append(2000,0);
    auto crc=record_crc(blob.data()+8,blob.size()-8);memcpy(blob.data()+4,&crc,4);
    RailPortals map;assert(map.open(blob.data(),blob.size(),1,2,1));
    float last=0;
    for(int s=950;s<=1050;++s){
        auto p=PortalFactor::exposure(map,0,s,s,50);
        assert(fabsf(p.cover+p.surface-1)<.00001f);
        assert(fabsf(p.cover-(s-950)*.01f)<.00001f);
        assert(p.cover>=last && p.cover-last<.0101f);
        last=p.cover;
    }
    for(int dir:{-1,1}){
        auto p=PortalFactor::exposure(map,0,1220-dir*250,1220+dir*250,20);
        assert(fabsf(p.cover-.8f)<.00001f && fabsf(p.surface-.2f)<.00001f);
    }
    auto gap=PortalFactor::exposure(map,0,1220,1220,100);
    assert(fabsf(gap.cover-.8f)<.00001f);
    auto empty=PortalFactor::exposure(map,0,1810,1950,30);
    assert(!empty.cover && !empty.surface);
}
static void recovery(){
    // Repeated evidence can make one half invisible at float precision.
    // Equally strong contrary observations must restore the prior.
    MotionPosterior law;
    float ratios[MotionLaw::Cells];
    float evidence=0;
    for(int reverse=0;reverse<=1;++reverse){
        for(int i=0;i<MotionLaw::Cells;++i)
            ratios[i]=((i<MotionLaw::Half)!=reverse)?1.5f:1/1.5f;
        for(int step=0;step<150;++step)evidence+=logf(law.condition(ratios));
        if(!reverse)assert(law.at(MotionLaw::Half)==1);
    }
    assert(fabsf(evidence)<.001f);
    for(int i=0;i<=MotionLaw::Cells;++i)assert(fabsf(law.at(i)-MotionLaw::normal(i))<.0001f);
    ViewHistory panels;
    assert(panels.weight(0,0)==1);
    panels={1000,UINT32_MAX-4000,5};
    float same=panels.weight(25999,1000),moved=panels.weight(25999,1800);
    assert(!panels.weight(panels.at,1000) && same>0 && moved>same && moved<1);
    ViewNoise sky;
    assert(sky.resolution(401)>0 && sky.resolution(399)-sky.resolution(401)<.01f);
    sky.correlationM*=2;sky.correlationS*=2;
    assert(panels.weight(25999,1800,sky)<moved);
    RadioNoise radio;
    float prior=radio.signal(3,2,2,0);
    radio.glDiscount=0;
    assert(radio.signal(3,2,2,0)<prior);
    radio.slope=0;
    assert(radio.signal(0,0,0,0)==radio.signal(9,5,0,0));
}
static void screening(){
    // A weak report is credible under a bore. On open track it can
    // also come from a shielded antenna. These hypotheses coexist.
    RailPortals map;
    RailPortals::End spans[]={{2000,RailPortals::Open},{4000,RailPortals::Bore}};
    assert(map.bind(spans,2));MotionPosterior law;ReceptionLaw rx;
    auto observe=[&](float contrast,float keep){
        RadioSample sample{0,contrast,.2f};
        auto path=[](float z){Forecast f;f.ok=true;f.dir=1;f.chain=2000+300*z;return f;};
        PhaseLikelihood observation;
        PortalFactor::score(observation.phase[0],rx,keep,sample,map,0,path);
        return law.condition(observation.phase[0]);
    };
    float keep=expf(-5.f/1800);
    float gain=observe(.7f,0);assert(gain>0 && law.median()>0);
    for(int i=1;i<72;++i)gain*=observe(.7f,keep);
    assert(rx.shielded[0]>.99f && fabsf(rx.shielded[23]-.12f)<1e-4);
    assert(law.at(6)>0 && std::isfinite(gain));
    // A persistent low count has little new information. A change
    // in the received sky can still recover open-track reception.
    float p=law.at(6);observe(.7f,keep);assert(law.at(6)>.99f*p);
    for(int i=0;i<60;++i)observe(-.8f,keep);
    assert(rx.shielded[0]<.05f && law.median()<0);
    // Unknown cover uses the neutral receiver model at every step.
    RailPortals absent;MotionPosterior unknown;ReceptionLaw neutral;
    for(int i=0;i<80;++i){
        auto path=[](float){return Forecast{};};
        PhaseLikelihood observation;
        PortalFactor::score(observation.phase[0],neutral,keep,{0,.7f,.2f},absent,0,path);
        assert(unknown.condition(observation.phase[0])==1);
    }
    for(int i=0;i<=MotionLaw::Cells;++i)assert(unknown.at(i)==MotionLaw::normal(i));
}
static void observations(){
    constexpr auto start=UINT32_MAX-9000;
    RailRadio rf;
    assert(!rf.sample(start,0,0,-1,-1,-1,-1) && !rf.available(start));
    assert(!rf.sample(start,0,1,7,3,4,0));
    assert(!rf.sample(start,0,1,7,3,1,1));
    float last=INFINITY;
    for(unsigned i=0;i<10;++i){
        auto t=start+i*5000;
        assert(rf.sample(t,0,3,14,i,i/2,0));
        auto r=rf.latest();
        float ratio=r.likelihood(1,0)/r.likelihood(0,1);
        assert(ratio>0 && ratio<last && r.likelihood(0,0)==1);
        assert(rf.available(t) && !rf.available(t+7000));
        assert(!rf.sample(t,0,3,14,0,0,0));
        if(i==3)assert(ratio>1);
        last=ratio;
    }
    assert(rf.count()==10 && rf.event(0).at==start);
    assert(rf.event(1).weight<rf.event(0).weight && rf.event(1).weight>0);
    rf.interrupt();assert(!rf.available(start+45000));
    assert(rf.sample(start+90000,0,3,14,2,2,0,2));
    assert(rf.latest().contrast>rf.event(2).contrast && rf.latest().weight>rf.event(2).weight);
    assert(rf.sample(start+500000,0,3,14,0,0,0) && rf.count()==1);
    for(unsigned i=1;i<=60;++i)assert(rf.sample(start+500000+5000*i,0,3,14,1,1,0));
    assert(rf.count()==48 && rf.event(0).at==start+565000);
    assert(rf.sample(start+810000,1,3,14,2,2,0) && rf.count()==1 && rf.line()==1);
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
    for(bool missing:{true,false}){
        RideSession s;s.pin(key,h);RailFusion bank;RailRadio radio;
        for(unsigned t=start-30;t<=end+5;t+=5){
            auto now=h.at+t*1000;bool low=t>=start && t<end;
            if(radio.sample(now,line,missing?0:1,15,low?0:6,low?0:3,0))
                bank.condition(tt,s,{},now,radio,map);
            if(t!=start+35 && t!=end+5)continue;
            auto e=bank.at(tt,s,{},now);auto d=bank.current(tt,s,{},now);
            assert(e.scheduleOnly && d && d->n==1 && e.point.chain==d->median());
            assert(!s.started && !s.events.n && !s.meter.visit_count && s.service.candidates==1);
            printf("VAE 2039 at +%u s (%s): median %.0f m, delay %+d s, %u summaries.\n",t,
                   missing?"missing reports":"zero signals",e.point.chain,e.point.delay,e.reports);
            if(missing)assert(!radio.count() && !e.reports && !e.shift && e.point.delay==0);
            else{
                assert(e.reports==radio.count() && e.shift>15 && e.shift<75);
                if(!low)assert(e.point.chain<q.stop(1).chain-250);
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

static void scenario(badge::FieldTrips& fields,const RailPortals& map,int line,Timetable& tt,const char* name,unsigned leg){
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
            if(auto p=s.joint.find(target);p && p->reports)++caught;
        }
    }
    assert(caught && s.events.n==0 && s.meter.visit_count==0 && s.reference().run<0);
    auto v=s.displayTrain();auto list=s.choices(tt,now);
    assert(s.service.candidates==before && sameRun(v,list.service.guess));
    assert(sameRun(v,target) && sameRun(list.items[0].key,v));
    assert(s.useTrain(tt,target,now));assert(sameRun(s.displayTrain(),target));
    auto pinned=RailFusion{}.at(tt,s,a,now);assert(pinned.point.ok);
    std::printf("Embedded %s after %s: %u dated trains, %zu synthetic fades, %u supported updates, leader %s.\n",name,tt.name(q.stop(leg).id),before,rf.size(),caught,v.run<0?"none":tt.label(v.run));
}
int main(int argc,char** argv){portals();observations();recovery();screening();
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
