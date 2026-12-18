// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/rail_fan.hpp"
#include "../tools/ridebook/energy_score.hpp"
#include <cassert>
#include <cstdio>

namespace {
using namespace ridebook;
using field::V;
struct Tracks {
    // The incoming edge is stored backwards. At the first turnout a
    // siding merges from behind. The second turnout splits symmetrically.
    V points[6]={{0,0},{1000,0},{2000,0},{0,90},{14000,1200},{14000,-1200}};
    field::Edge links[5]={{1,0,0},{1,2,0},{1,3,2},{2,4,0},{5,2,0}};
    int cut=-1;
    bool loaded(int i)const{return i!=cut;}
    bool onRoute(int)const{return false;}
    V node(int i)const{return points[i];}
    field::Edge edge(int i)const{return links[i];}
    template<class F> void nearby(V,float,F f)const{for(int i=0;i<5;++i)f(i);}
    template<class F> void incident(int k,F f)const{
        for(int i=0;i<5;++i)if(links[i].a==k || links[i].b==k)f(i);
    }
};
struct Journey {
    Tracks graph;
    field::Tracker<Tracks,true> filter{graph};
    RailFan<Tracks> fan;
    PositionDensity law;
    field::Axis axes[field::BeamSize];
    field::Pose pose;
    Journey(TurnNoise tuning={}):fan(graph,tuning){filter.update({1,{250,0},{25,0},3});}
    bool query(float seconds,unsigned slots=6,RailGoal goal={}){
        return fan.project(filter,1+seconds,slots,goal,law,axes,pose);
    }
    V point(unsigned i,float shift=0)const{return fan.trace(filter,axes[i],shift).p;}
    float north()const{
        float mass=0;
        for(unsigned j=0;j<law.n;++j)if(point(j).y>0)mass+=law.paths[j].mass;
        return mass/law.total;
    }
};
void motion(){
    Journey j;
    assert(j.query(0) && j.pose.p.x==250 && j.pose.d.x==1);
    assert(j.point(0,-10).x==240 && j.point(0,10).x==260);
    assert(j.query(50) && !j.law.partial && j.pose.p.x==1500 && j.pose.p.y==0);
    assert(j.point(0,-600).x==900); // backwards through the merge, on our incoming track
    assert(j.query(120) && j.law.n==2 && !j.law.partial);
    assert(j.pose.state==field::Stale && j.pose.p.x>3200 && fabsf(j.pose.p.y)>120);
    assert(fabsf(j.north()-.5f)<.00001f && fabsf(j.law.total-1)<.00001f);
    assert(j.point(0).y*j.point(1).y<0);
    assert(j.point(0,-1500).x==1750 && j.point(1,-1500).x==1750);
    assert(j.point(0,-2600).x==650 && j.point(1,-2600).x==650);
    // The forecast recorder must walk the same two branches as the map.
    float north=0,south=0;
    assert(energyPoints(j.law,[&](unsigned i,float s){return j.point(i,s);},
        [](unsigned,float){return TrackLaw{{},{}};},[&](unsigned,float,float y,float p){
            if(y>0)north+=p;
            if(y<0)south+=p;
            return true;
        }));
    assert(north>.45f && fabsf(north-south)<.00001f);
    // A camera query, an older observation time and an identical redraw
    // must all preserve the original conditional weights.
    auto axis=j.axes[0];auto saved=j.pose.p;
    assert(j.query(200) && j.pose.p.x>saved.x);
    assert(j.query(10) && j.law.n==1 && j.pose.p.x==500);
    assert(field::norm(j.fan.trace(j.filter,axis,0).p-saved)<.01f);
    assert(j.query(120) && field::norm(j.pose.p-saved)<.01f && fabsf(j.north()-.5f)<.00001f);
    assert(j.query(120,1) && j.law.partial && j.law.n==1 && fabsf(j.law.omittedMass-.5f)<.00001f);
    assert(j.query(120) && !j.law.partial && j.law.n==2);
}
void evidence(){
    Journey j;
    RailGoal goal{{2000,8000},35,true};
    assert(j.query(120,6,goal) && j.north()>.5f && j.north()<1 && j.pose.p.x>3250);
    float p=j.north();
    goal.next.y*=-1;
    assert(j.query(120,6,goal) && fabsf(j.north()-(1-p))<.00001f);
    TurnNoise n;n.goal=0;n.paceWeight=0;
    Journey neutral(n);
    assert(neutral.query(120,6,goal) && fabsf(neutral.north()-.5f)<.00001f && neutral.pose.p.x<3250);
    neutral.graph.links[3].flags=2;
    assert(neutral.query(120) && neutral.north()<.5f && neutral.north()>0);
    // A new receiver fix updates the graph. The old prediction is never
    // another receiver observation, even if it followed the other fork.
    j.filter.update({121,{3250,125},{25,2.5f},5});j.fan.clear();
    assert(j.query(120) && j.pose.p.y>100 && j.law.paths[0].sigma<10);
}
void frontier(){
    Journey j;j.graph.cut=1;
    assert(j.query(10) && j.fan.pending()==1 && !j.law.partial);
    assert(j.query(30) && j.law.partial && fabsf(j.law.omittedMass-.5f)<.00001f);
    assert(j.pose.p.x<1000 && j.law.atom(0)<.00001f);
    assert(!j.query(160) && j.law.partial && j.law.omittedMass==1);
    j.graph.cut=-1;j.fan.clear();
    assert(j.query(160) && j.pose.p.x>4100 && !j.law.partial);
}
}
int main(){motion();evidence();frontier();std::puts("Rail fan: fork, merge, time, coverage, receiver and branch budgets passed.");}
