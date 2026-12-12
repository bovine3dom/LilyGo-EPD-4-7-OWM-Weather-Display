// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/rail_display.h"
#include "../tools/field_atlas/ink.hpp"
#include <vector>
#include <cassert>
#include <iostream>
using namespace badge;
struct World {
    RailDisplay seat;float end=15000;uint32_t t=0;Location on{};field::Pose graph{{},{},0,-1,field::Free};
    static field::Pose project(float s,int dir,float v,field::State k){return {{s,0},{float(dir),0},v,-1,k};}
    Location search(const RailBand& b)const{return alongRail(2,[&](unsigned i){return i?end:0.f;},[&](unsigned i){return field::V{i?end:0.f,0};},b);}
    void fix(uint32_t tick,float x,float y,float v,bool verified=false,bool stop=false,bool pin=true,bool alt=false){
        t=tick;on=std::fabs(y)<=175?Location{x,v>2?1:0,y*y}:Location{};
        graph=verified?field::Pose{{x,alt?y:0},{1,0},v,2,field::Tracked}:field::Pose{{x,y},{1,0},v,-1,field::Free};
        seat.observe(t,{x,y},{1,0},v*3.6f,7,0,on,graph,alt?2.f:std::fabs(y)<=150?std::fabs(y):-1,stop,pin,end,NAN,project,[&](auto b){return search(b);});}
    RailDisplay::Result ink(uint32_t tick)const{return seat.railPoint(tick,0,end,graph,on,project);}
};
static void confidenceInk(){
    World w;MapEstimate e;ridebook::RailEstimate estimate;
    estimate.point={true,false,5000,25,1};
    ridebook::PositionDensity law;
    law.add({},5000,8,1,false);
    assert(law.nearby(law.median())>.99f);
    law.partial=true;assert(std::isnan(law.nearby(law.median())));
    law.clear();law.add({},5000,40,1,false);assert(law.nearby(law.median())<.5f);
    law.clear();law.add({},5000,0,.8f,true);law.add({},4975,0,.1f,false);law.add({},5025,0,.1f,false);
    assert(law.nearby(law.median())==1);
    law.add({},5300,0,.2f,false);assert(law.nearby(law.median())<.9f);
    std::vector<uint8_t> base(field::Plane,0xaa),frame(field::Plane);
    field::Marker marker(base.data(),frame.data(),900,540);
    for(int h:{-1,0,13,48})for(bool precise:{false,true,false}){
        estimate.nearby=precise?.90f:.8999f;
        assert(e.service(estimate,true,false,true,w.project) && e.pose.state==field::Coasting);
        assert(marker.move(400,270,h,e.hollow()));
        assert(bool(frame[270*field::Stride+50]&0x80)==precise);
        assert(!marker.move(400,270,h,e.hollow()));
    }
    assert(marker.move(-40,-40,0,true) && base==frame);
    e={};e.pose.state=field::Tracked;assert(!e.hollow());e.pose.state=field::Stale;assert(e.hollow());
}
int main(){confidenceInk();World w;w.fix(1000,2500,10000,18);assert(!w.ink(1000).visible);
    w.fix(2000,2500,2,18,true);float last=2500;
    for(int i=1;i<=5;++i){w.fix(2000+i*1000,2500+i*19,70+i*7,18);auto r=w.ink(w.t);assert(r.visible && r.pose.p.y==0 && r.pose.p.x>last+10);last=r.pose.p.x;}
    auto t=w.t;w.fix(t+1000,last+68,300,18);auto lake=w.ink(w.t);assert(lake.visible && lake.pose.p.y==0 && lake.pose.p.x>last+20 && lake.pose.p.x<last+68);
    // A very distant outlier supplies practically zero weight. The predicted map point never becomes a GPS anchor.
    w.fix(t+30000,1000000,4000000,20);auto coast=w.ink(w.t);assert(coast.pose.p.y==0);
    // Retain the alternate railway as evidence for another train. A pin and
    // an automatic confirmation use only the selected service's posterior.
    w.fix(t+300000,9000,6000,30,true,false,false,true);assert(w.ink(w.t).pose.p.y==6000 && w.seat.independent());
    w.graph.edge=-1;auto held=w.ink(w.t+10000);assert(held.pose.p.y==6000);
    ridebook::RailEstimate estimate;estimate.point={true,false,5000,25,1};
    for(bool gap:{false,true}){
        MapEstimate e;e.pose=held.pose;e.visible=true;
        assert(e.service(estimate,true,!gap,gap,w.project) && e.queried && e.visible && e.pose.p.y==0 && e.pose.p.x==5000);
        assert(e.service({},true,!gap,gap,w.project) && e.queried && !e.visible && e.loc.s<0);
        assert(!e.service({},false,!gap,gap,w.project));}
    World indoor;indoor.fix(1200,3000,70,0,false,true,true);assert(!indoor.seat.atStation());
    // A wrong same-line chain must also recover. A subsequent weak fix uses the corrected location.
    World jump;jump.fix(1000,500,0,20,true);jump.fix(2000,8500,3,20,true);jump.fix(3000,8520,100,20);assert(jump.ink(3000).pose.p.x>8400);
    World wide;wide.graph={{1200,0},{1,0},20,5,field::Coasting};
    wide.seat.observe(1000,{1200,200},{1,0},72,5,0,{},wide.graph,200,false,false,wide.end,NAN,World::project,[&](auto b){return wide.search(b);});
    wide.fix(3000,1260,1000,20);auto hold=wide.ink(3000);
    assert(hold.visible && !hold.speed && hold.pose.state==field::Stale && hold.pose.p.x==1200 && hold.pose.p.y==0);
    World p;p.fix(1000,3000,2,15,true);
    for(unsigned i=1;i<=22;++i)p.fix(1000+i*1000,3000,55+i,1.3f); // no observed station stop
    assert(!p.seat.atStation() && p.ink(p.t).pose.p.y==0);
    p.fix(25000,3000,1,0,true,true); // caller supplies a confirmed measured platform stand
    for(unsigned i=1;i<=35;++i)p.fix(25000+1000*i,3000,2*i,1.8f);
    assert(p.seat.atStation());assert(p.ink(p.t+120000).pose.p.y==70);
    p.fix(190000,3000,0,8,true);p.fix(194000,3032,0,8,true);assert(!p.seat.atStation());
    std::cout<<"Rail display: lake fix advances measured chain; other railway and wrong chain recover; station walk needs an observed stop.\n";
}
