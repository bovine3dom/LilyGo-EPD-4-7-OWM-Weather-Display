// SPDX-License-Identifier: GPL-3.0-only
// Replay the embedded detector and blind scorer against the exact flash pack, on a host CPU.
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../tools/ridebook/rail_radio.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>
using namespace ridebook;
using Bytes=std::vector<uint8_t>;
static Bytes bytes(const char* p){std::ifstream f(p,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
static void observations(){
    Fades detector;Fade out;TunnelAnchor a{{20000,1000,1,0},UINT32_MAX-9000,0,0,20},wrong=a;wrong.fix.chain=8000;
    int pairs=0;for(unsigned t=0;t<=75;t+=5){bool low=t>=15 && t<55;
        pairs+=detector.feed(a.at+t*1000,reception(3,17,low?1:6,low?1:3,0),t<15?a:wrong,out);}
    assert(pairs==1 && out.before.fix.chain==1000 && out.outLo-out.inHi==35000 && out.outHi-out.inLo==45000);
    for(int interrupt:{1,2,3,4}){detector={};pairs=0;
        for(unsigned t=0;t<=75;t+=5){if(t==35 && interrupt==2)detector={};if(t>=30 && t<=45 && interrupt==3)continue;
            bool low=t>=15 && t<55;auto level=reception(t==35 && interrupt==1?0:3,17,low?1:6,low?1:3,t==35 && interrupt==4?-1:0);
            pairs+=detector.feed(a.at+t*1000,level,a,out);}assert(!pairs);}
}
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
    for(int t=int(rf[0].first)-40;t<=int(rf.back().second)+50;t+=5){bool low=false;for(auto p:rf)low|=p.first<=t && t<p.second;
        now=a.at+t*1000;radio.sample(now,reception(3,17,low?1:6,low?1:3,0),line,a);}
    assert(radio.pairs()>=2 && s.events.n==0 && s.meter.visit_count==0 && s.reference().run<0);
    for(unsigned j=0;j<s.coast.n;++j)std::printf("  %s: %d pairs (-1: incomplete path)\n",tt.label(s.coast.keys[j].run),radio.matches(tt.plan(s.coast.keys[j]),map));
    auto v=radio.vote(tt,s.coast,s.service.candidates,map,now);assert(v.run<0 || sameRun(v,target));
    auto before=s.service.candidates;s.tunnelGuess=v;assert(s.service.candidates==before);
    assert(radio.vote(tt,s.coast,before+1,map,now).run<0 && radio.vote(tt,s.coast,before,map,now+1800001).run<0);
    s.selected=target;assert(sameRun(s.displayTrain(),target));
    std::printf("Embedded %s after %s: %u dated trains, %u synthetic pairs, vote %s.\n",name,tt.name(q.stop(leg).id),before,radio.pairs(),v.run<0?"none":tt.label(v.run));
    return {before,radio.pairs(),v,target};
}
int main(int argc,char** argv){observations();if(argc==2 && !std::strcmp(argv[1],"--receiver")){
    Fades d;Fade f;unsigned t,groups;int n,cn,g,q;
    while(std::scanf("%u %u %d %d %d %d",&t,&groups,&n,&cn,&g,&q)==6){
        if(d.feed(t,reception(groups,n,cn,g,q),{},f))std::printf("%u %u\n",f.outLo-f.inHi,f.outHi-f.inLo);}
    return 0;}
    assert(argc==4);auto book=bytes(argv[1]),graph=bytes(argv[2]),blob=bytes(argv[3]);badge::FieldTrips fields;assert(fields.begin(book.data(),book.size()));
    RailPortals map;auto a=record_crc(book.data(),book.size()),b=record_crc(graph.data(),graph.size());
    assert(!map.open(blob.data(),blob.size()-1,a,b,fields.count()) && !map.open(blob.data(),blob.size(),a^1,b,fields.count()));
    assert(map.open(blob.data(),blob.size(),a,b,fields.count()) && map.count(-1)==0);
    assert(map.at(-1,500).kind==RailPortals::Unknown && map.at(0,NAN).kind==RailPortals::Unknown);
    unsigned votes=0;for(unsigned j=0;j<fields.count();++j){
        for(unsigned k=0;k<map.count(j);++k){auto s=map.span(j,k);assert(map.at(j,s.lo).hi==s.hi && map.at(j,(s.lo+s.hi)/2).kind==s.kind);}
        assert(map.at(j,map.span(j,map.count(j)-1).hi).kind==RailPortals::Unknown);
        Timetable tt;assert(fields.open(j,tt,nullptr,0));
        if(std::string(fields.title(j))=="Ponente"){auto r=scenario(fields,map,j,tt,"IC 633",1);votes+=r.vote.run>=0;}
        if(std::string(fields.title(j))=="Cote dAzur"){auto r=scenario(fields,map,j,tt,"C13 881207",0);votes+=r.vote.run>=0;
            auto tied=scenario(fields,map,j,tt,"C13 881207",1);assert(tied.vote.run<0);}}
    assert(votes==2);std::printf("%zu bytes of ride RF state; no SD, USB or network input.\n",sizeof(RailRadio));}
