// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/rail_display.h"
#include "../firmware/atlas_pro/src/flight_energy.h"
#include "../tools/field_atlas/ink.hpp"
#include "../firmware/atlas_pro/src/rail_ribbon.h"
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
    ridebook::PositionDensity law;
    MapEstimate ink(uint32_t tick){
        MapEstimate out;
        if(seat.atStation())seat.stationEstimate(out,law,tick);
        else if(!seat.independent()){
            auto& m=seat.measured();
            out.line(law,m,m.predict(1,tick,end),tick,end,project);
        }
        assert(!out.visible() || (out.density()==&law && law.n));
        return out;
    }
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
    assert(e.service(estimate,nullptr,true,true,false,w.project) && !e.visible());
    law.clear();law.add({},5100,8,1,false);
    assert(e.service(estimate,&law,true,true,false,w.project) && !e.visible()); // wrong median
    law.clear();law.add({},5000,8,1,false);
    std::vector<uint8_t> base(field::Plane,0xaa),frame(field::Plane);
    field::Marker marker(base.data(),frame.data(),900,540);
    for(int h:{-1,0,13,48})for(bool precise:{false,true,false}){
        estimate.nearby=precise?.90f:.8999f;
        assert(e.service(estimate,&law,true,false,true,w.project) && e.pose.state==field::Coasting);
        assert(marker.move(400,270,h,e.hollow()));
        assert(bool(frame[270*field::Stride+50]&0x80)==precise);
        assert(!marker.move(400,270,h,e.hollow()));
    }
    assert(marker.move(-40,-40,0,true) && base==frame);
    law.clear();assert(!e.visible() && e.hollow());
}
struct Network {
    field::V node(int i)const{return {float((i%3)*400),i>=3?20.f:0.f};}
    field::Edge edge(int i)const{int a=i+i/2;return {a,a+1,0};}
    bool onRoute(int)const{return false;}
    template<class F> void nearby(field::V,float,F f)const{for(int i=0;i<4;++i)f(i);}
    template<class F> void incident(int n,F f)const{
        for(int i=0;i<4;++i)if(edge(i).a==n || edge(i).b==n)f(i);
    }
};
struct Junction: Network {
    field::Edge edge(int i)const{return i==4?field::Edge{1,4,0}:Network::edge(i);}
    template<class F> void incident(int n,F f)const{
        Network::incident(n,f);if(n==1 || n==4)f(4);
    }
};
struct Bend: Network {
    field::V node(int i)const{
        if(i==2)return {400,400};
        if(i>=3)return {float(i*400),0};
        return Network::node(i);
    }
};
static void edges(){
    Network g;field::Tracker<Network,true> filter(g);
    field::Axis a{0,1,397},b{1,-1,2};
    float offset;int sign;
    assert(filter.relative(a,b,offset,sign) && offset==5 && sign==-1);
    for(float delta:{-8.f,-2.f,0.f,7.f}){
        auto one=filter.trace(a,offset+delta*sign),two=filter.trace(b,delta);
        assert(field::norm(one.p-two.p)<.001f);
    }
    assert(filter.relative(b,a,offset,sign) && offset==5 && sign==-1);
    assert(!filter.relative(a,{2,1,397},offset,sign));
    Junction fork;field::Tracker<Junction,true> branched(fork);
    assert(!branched.relative(a,b,offset,sign));
    branched.update({1,{397,0},{20,0},3});
    field::Component choice;
    assert(branched.component(1,1,choice) && choice.origin.id==1);

    filter.update({1,{397,0},{20,0},3});
    MapEstimate e;ridebook::PositionDensity law;
    // A cut at 400 m adds no peak for a fix at 397 m or on the cut.
    assert(e.network(law,filter,1,"track") && law.n==2 && e.pose.p.x==397);
    assert(!e.axes.same(0,1) && e.train.trackProbability>.9f && !e.hollow());
    filter.reset();filter.update({1,{400,0},{20,0},3});
    assert(e.network(law,filter,1,"track") && law.n==2 && e.pose.p.x==400);
    // Inside a right-angle bend, the two distinct projections survive.
    // The marker lies between them on the continuous track.
    Bend bend;field::Tracker<Bend,true> curve(bend);
    curve.update({1,{397,3},{0,0},3});
    assert(e.network(law,curve,1,"track") && law.n==2);
    BandProfiles profiles(law,&e.axes);
    assert(profiles.count==1 && field::norm(e.pose.p-field::V{400,0})<.01f);
    assert(e.train.trackProbability==1 && !e.hollow());
    assert(fabsf(profiles.mass(law,0,-100,e.axes.graphCentre)-.5f*e.train.trackProbability)<.00001f);
    for(unsigned i=0;i<law.n;++i){
        field::Component c;assert(curve.component(1,i,c));
        assert(field::norm(e.axes.at(i,law.paths[i].chain).p-c.mean.p)<.001f);
    }
    curve.reset();curve.update({1,{403,-3},{0,0},3});
    assert(e.network(law,curve,1,"track") && law.n==1 && e.pose.p.x==400 && e.pose.p.y==0);
    curve.reset();curve.update({1,{-5,0},{0,0},3});
    assert(e.network(law,curve,1,"track") && law.n==1 && e.pose.p.x==0);
}
static void unscheduled(){
    Network g;field::Tracker<Network,true> filter(g);
    MapEstimate e;ridebook::PositionDensity law;
    assert(!e.network(law,filter,0,"track") && !e.visible());
    filter.update({1,{250,10},{20,0},10});
    assert(e.network(law,filter,1,"track") && e.visible() && e.density()==&law);
    assert(law.n>=2 && e.hollow() && e.train.trackProbability<=.5f);
    assert(e.pose.p.y==0 && e.pose.p.x==250);
    std::vector<uint8_t> base(field::Plane),fb(field::Plane);
    Page camera{250,10,.5f,1,0,0,0,0,0};
    auto noTimetable=[](float){assert(false);return field::Pose{};};
    // Splitting a density into two phases on the same axis changes
    // neither the displayed widths nor the pixels on the other track.
    {
        ridebook::PositionDensity joined,split;
        joined.add({},0,7,.75f,false);joined.add({},0,7,.25f,false);
        split.add({},0,7,.4f,false);split.add({},0,7,.35f,false);split.add({},0,7,.25f,false);
        auto axes=e.axes;
        axes.origin[0]={0,1,250};axes.origin[1]={2,1,250};
        auto n=drawRibbon(fb.data(),base.data(),camera,{},false,MapRows,joined,0,noTimetable,&axes);
        auto before=fb;
        axes.origin[2]=axes.origin[1];axes.origin[1]=axes.origin[0];
        assert(n && n==drawRibbon(fb.data(),base.data(),camera,{},false,MapRows,split,0,noTimetable,&axes));
        assert(fb==before && !ribbonWidth(.000371f));
    }
    auto count=drawRibbon(fb.data(),base.data(),camera,{},false,MapRows,law,0,noTimetable,&e.axes);
    assert(count>40 && fb!=base);
    // A band redraw reuses the panel frame. Exercise every bit alignment,
    // a change in heading, overlapping moves and all four clipped sides.
    const auto band=fb;
    for(int pass=0;pass<4;++pass){
        if(pass%2)assert(drawRibbon(fb.data(),base.data(),camera,{},false,MapRows,law,0,noTimetable,&e.axes)==count);
        auto& clean=pass%2?band:base;
        field::Marker moving(pass%2?fb.data():base.data(),fb.data(),MapRows,540);
        assert(fb==clean);
        for(int y:{0,1,269,270,539})for(int x:{0,1,444,445,446,447,448,449,450,451,MapRows-1}){
            for(int h:{-1,0,9,47}){
                assert(moving.move(x,y,h,h<0));
                std::vector<uint8_t> expected(field::Plane);
                field::Marker reference(clean.data(),expected.data(),MapRows,540);
                reference.move(x,y,h,h<0);
                assert(fb==expected);
            }
        }
        assert(moving.move(-40,-40,0,true) && fb==clean);
    }
    auto centre=filter.predict(1);
    assert(centre.p.x==250 && centre.p.y==0);
    float start=law.paths[0].sigma;
    MapEstimate ahead;
    assert(ahead.network(law,filter,10,"gap"));
    assert(law.paths[0].sigma>start && ahead.pose.edge==1 && ahead.pose.p.x==430);
    assert(ahead.axes.at(0,-60).p.x==370);
    assert(ahead.axes.at(0,law.paths[0].low).p.x>250);
    assert(filter.predict(1).p.x==250); // ribbon walks never move the filter
    FlightEnergy job;FlightRow sample;sample.kind=18;
    auto unused=[](float){assert(false);return field::V{};};
    job.start(sample,ahead,{430,10},4,unused);
    assert(job.pending && job.row.speed>1 && (job.row.flags&64));
    MapEstimate limited;
    assert(limited.network(law,filter,10,"limit",{1,100,8}));
    assert(limited.pose.p.x==350 && limited.pose.v==8 && law.n>=2);
    MapEstimate missed;
    filter.update({11,{300,5000},{20,0},10});
    assert(missed.network(law,filter,12,"gap") && law.n>=2 && missed.hollow());
    MapEstimate stale;
    assert(stale.network(law,filter,90,"gap") && stale.pose.state==field::Stale && stale.pose.p.x==800);
    assert(law.atom(0)>=.499f);
    filter.reset();
    assert(!e.network(law,filter,90,"gap") && !e.visible());
    // The filter and its paths have been erased. The job still has
    // both branches of the original forecast, in map coordinates.
    unsigned steps=1;
    while(!job.step())assert(++steps<=192);
    assert(int(steps)==job.row.speed && !job.pending && !job.step());
    assert((job.row.flags&16) && job.row.x>0 && job.row.x<10000 && job.row.chain>0);
    MapEstimate foot;foot.station(law,{250,10},12,0);
    assert(foot.visible() && foot.axes.onFoot && foot.hollow());
    job.start(sample,foot,{250,10},4,unused);
    while(!job.step()){}
    assert(job.row.speed==144 && (job.row.flags&16));
    assert(drawRibbon(fb.data(),base.data(),camera,{},false,MapRows,law,0,noTimetable,&foot.axes)==2);
}
int main(){edges();unscheduled();confidenceInk();World w;w.fix(1000,2500,10000,18);assert(!w.ink(1000).visible());
    w.fix(2000,2500,2,18,true);float last=2500;
    for(int i=1;i<=5;++i){w.fix(2000+i*1000,2500+i*19,70+i*7,18);auto r=w.ink(w.t);assert(r.visible() && r.pose.p.y==0 && r.pose.p.x>last+10);last=r.pose.p.x;}
    auto t=w.t;w.fix(t+1000,last+68,300,18);auto lake=w.ink(w.t);assert(lake.visible() && lake.pose.p.y==0 && lake.pose.p.x>last+20 && lake.pose.p.x<last+68);
    // A very distant outlier supplies practically zero weight. The predicted map point never becomes a GPS anchor.
    w.fix(t+30000,1000000,4000000,20);auto coast=w.ink(w.t);assert(coast.pose.p.y==0);
    // Retain the alternate railway as evidence for another train. A pin and
    // an automatic confirmation use only the selected service's posterior.
    w.fix(t+300000,9000,6000,30,true,false,false,true);assert(!w.ink(w.t).visible() && w.seat.independent());
    ridebook::RailEstimate estimate;estimate.point={true,false,5000,25,1};
    ridebook::PositionDensity law;law.add({},5000,8,1,false);
    for(bool gap:{false,true}){
        MapEstimate e;e.pose=w.graph;
        assert(e.service(estimate,&law,true,!gap,gap,w.project) && e.queried && e.visible() && e.pose.p.y==0 && e.pose.p.x==5000);
        assert(e.service({},nullptr,true,!gap,gap,w.project) && e.queried && !e.visible() && e.loc.s<0);
        assert(!e.service({},nullptr,false,!gap,gap,w.project));
        assert(!e.service(estimate,&law,false,!gap,false,w.project));
        assert(e.service(estimate,&law,false,!gap,true,w.project));
        assert(e.estimatedKmh()==-1);
        e.train.meanSpeed=19.5f;
        assert(e.estimatedKmh()==70);
        // Incomplete service search: report the speed on the displayed
        // path, not a mean over an arbitrary subset of trains.
        law.partial=true;e.train.point.speed=14.7f;
        assert(e.estimatedKmh()==55 && !e.speedKnown);
        e.train.meanSpeed=NAN;assert(e.estimatedKmh()==55);
        e.train.point.speed=NAN;assert(e.estimatedKmh()==-1);
        e.train.point.speed=25;law.partial=false;
        e.speedKnown=true;assert(e.estimatedKmh()==90);
        e.train.pastEnd=true;assert(e.estimatedKmh()==-1);}
    FlightEnergy job;FlightRow sample;sample.kind=18;MapEstimate dwell;
    law.clear();law.add({},5000,0,1,true);estimate.views=3;estimate.reports=8;
    assert(dwell.service(estimate,&law,true,false,true,w.project));
    job.start(sample,dwell,{5003,4},2,[](float s){return field::V{s,0};});
    assert(job.step() && job.row.flags==(16|32) && job.row.y==500 && job.row.chain==0);
    assert(job.row.prior==177 && job.row.planned==8 && job.row.predicted==3);
    World indoor;indoor.fix(1200,3000,70,0,false,true,true);assert(!indoor.seat.atStation());
    // A wrong same-line chain must also recover. A subsequent weak fix uses the corrected location.
    World jump;jump.fix(1000,500,0,20,true);jump.fix(2000,8500,3,20,true);jump.fix(3000,8520,100,20);assert(jump.ink(3000).pose.p.x>8400);
    assert(!w.ink(w.t+10000).visible()); // never re-use the old line for a new railway
    World p;p.fix(1000,3000,2,15,true);
    for(unsigned i=1;i<=22;++i)p.fix(1000+i*1000,3000,55+i,1.3f); // no observed station stop
    assert(!p.seat.atStation() && p.ink(p.t).pose.p.y==0);
    p.fix(25000,3000,1,0,true,true); // caller supplies a confirmed measured platform stand
    for(unsigned i=1;i<=35;++i)p.fix(25000+1000*i,3000,2*i,1.8f);
    assert(p.seat.atStation());assert(p.ink(p.t+120000).visible() && p.ink(p.t+120000).pose.p.y==70);
    p.fix(190000,3000,0,8,true);p.fix(194000,3032,0,8,true);assert(!p.seat.atStation());
    std::cout<<"Rail display: lake fix advances measured chain; other railway and wrong chain recover; station walk needs an observed stop.\n";
}
