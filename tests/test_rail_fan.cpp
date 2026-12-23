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
void rangeEvidence(){
    Journey j;
    assert(j.query(150) && fabsf(j.north()-.5f)<.00001f);
    auto favor=[&](int side){
        return j.fan.condition(j.filter,151,j.law,[&](auto point,float a,float b,float speed,const field::Component& c){
            assert(speed>0 && c.age==150);
            return point(.5f*(a+b)).p.y*side>0?4.f:1.f;
        });
    };
    assert(favor(1));
    assert(j.query(150) && j.north()>.77f && j.pose.p.y>0);
    float mass=j.north();
    assert(j.query(220) && j.north()>.77f);
    Journey before;
    assert(before.query(100) && j.query(100) && j.north()==before.north());
    assert(j.query(150) && j.north()==mass);
    assert(favor(-1) && favor(-1));
    assert(j.query(150) && j.north()<.25f && j.pose.p.y<0);
    assert(fabsf(j.law.total-1)<.00001f);
    j.fan.forgetEvidence();assert(j.query(150) && fabsf(j.north()-.5f)<.00001f);
    // Evidence from the common approach goes to both exits. An
    // informative distance vote also moves the median on a single line.
    assert(j.fan.condition(j.filter,31,j.law,[](auto point,float a,float b,float,const auto&){
        return point(.5f*(a+b)).p.x>1000?3.f:1.f;
    }));
    assert(j.query(30) && j.pose.p.x>1000);
    TurnNoise n;n.rangeDiffusion=0;
    Journey frozen(n);
    assert(frozen.fan.condition(frozen.filter,31,frozen.law,[](auto point,float a,float b,float,const auto&){
        return point(.5f*(a+b)).p.x>1000?3.f:1.f;
    }));
    assert(frozen.query(30) && j.pose.p.x==frozen.pose.p.x);
    assert(j.query(50) && frozen.query(50));
    assert(j.pose.p.x>1500 && j.pose.p.x<frozen.pose.p.x);
    assert(j.query(150) && fabsf(j.north()-.5f)<.0001f);
    j.fan.clear();assert(j.query(30) && fabsf(j.pose.p.x-1000)<.01f);
}
void motion(){
    Journey j;
    assert(j.query(0) && j.pose.p.x==250 && j.pose.d.x==1);
    assert(j.point(0,-10).x==240 && j.point(0,10).x==260);
    assert(j.query(50) && !j.law.partial && fabsf(j.pose.p.x-1500)<.01f && j.pose.p.y==0);
    assert(j.point(0,-600).x==900); // backwards through the merge, on our incoming track
    // At 70 s half the mass has crossed the turnout. Its approaches
    // coincide, so only 25% can be lost when we keep a single exit.
    assert(j.query(70) && j.law.n==2 && !j.law.partial);
    assert(fabsf(j.law.paths[0].mass-.75f)<.00001f);
    assert(fabsf(j.pose.p.x-2000)<.01f);
    assert(fabsf(j.law.below(0)-.5f)<.00001f);
    assert(j.query(70,1) && fabsf(j.law.omittedMass-.25f)<.00001f);
    assert(j.query(150) && j.law.n==2 && !j.law.partial);
    assert(j.pose.state==field::Stale && j.pose.p.x>3900 && fabsf(j.pose.p.y)>190);
    assert(fabsf(j.north()-.5f)<.00001f && fabsf(j.law.total-1)<.00001f);
    assert(j.point(0).y*j.point(1).y<0);
    assert(j.point(0,-2250).x==1750 && j.point(1,-2250).x==1750);
    assert(j.point(0,-3350).x==650 && j.point(1,-3350).x==650);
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
    assert(j.query(150) && field::norm(j.pose.p-saved)<.01f && fabsf(j.north()-.5f)<.00001f);
    assert(j.query(150,1) && j.law.partial && j.law.n==1 && fabsf(j.law.omittedMass-.5f)<.00001f);
    assert(j.query(150) && !j.law.partial && j.law.n==2);
}
void evidence(){
    Journey j;
    RailGoal goal{{2000,8000},35,true};
    assert(j.query(150,6,goal) && j.north()>.5f && j.north()<1 && j.pose.p.x>4000);
    float p=j.north();
    goal.next.y*=-1;
    assert(j.query(150,6,goal) && fabsf(j.north()-(1-p))<.00001f);
    TurnNoise n;n.goal=0;n.paceWeight=0;
    Journey neutral(n);
    assert(neutral.query(150,6,goal) && fabsf(neutral.north()-.5f)<.00001f && neutral.pose.p.x<4000);
    neutral.graph.links[3].flags=2;
    assert(neutral.query(150) && neutral.north()<.5f && neutral.north()>0);
    // A new receiver fix updates the graph. The old prediction is never
    // another receiver observation, even if it followed the other fork.
    j.filter.update({121,{3250,125},{25,2.5f},5});j.fan.clear();
    assert(j.query(120) && j.pose.p.y>100 && j.law.paths[0].sigma<10);
}
struct Loop: Tracks {
    field::Edge edge(int i)const{return i==5?field::Edge{4,5,0}:Tracks::edge(i);}
    template<class F> void incident(int k,F f)const{
        Tracks::incident(k,f);if(k==4 || k==5)f(5);
    }
};
void rejoin(){
    Loop loop;
    loop.points[2]={2000,100};loop.points[3]={2000,-100};loop.points[4]={3000,0};loop.points[5]={20000,0};
    loop.links[2]={1,3,0};loop.links[4]={3,4,0};
    field::Tracker<Loop,true> bank(loop);
    RailFan<Loop> fan(loop);
    PositionDensity law;field::Axis axes[field::BeamSize];field::Pose pose;
    bank.update({1,{250,0},{25,0},3});
    assert(fan.project(bank,81,6,{},law,axes,pose) && law.n==2);
    assert(fan.project(bank,301,6,{},law,axes,pose) && law.n==1 && !law.partial);
    assert(fabsf(law.total-1)<.00001f && pose.p.y==0 && fabsf(pose.p.x-7740)<1);
    // Re-project the split before both tails have passed the merge.
    assert(fan.project(bank,81,6,{},law,axes,pose) && law.n==2 && !law.partial);
}
void departure(){
    DepartureNoise dep{.8f};
    assert(dep.moving(0)==0 && dep.moving(600)>.5f);
    assert(dep.extra(0,0,1).metres==0 && dep.extra(15,0,.5f).metres==0);
    assert(dep.extra(10,0,1).metres<=.5f*TrainRates::Power*100);
    assert(dep.extra(600,0,1).metres>9000 && dep.extra(600,0,0).metres==0);
    assert(dep.extra(600,1,.75f).metres>dep.extra(600,3,.75f).metres);
    DepartureNoise calls{1};calls.publicShare=1;
    assert(fabsf(calls.moving(120)-(1-.16159f))<.00001f);
    assert(fabsf(calls.moving(120,120)-(1-.06395f/.16159f))<.00001f);
    assert(publicStop(3600)>0 && publicStop(3600)<publicStop(1800));
    auto trial=departureTrial();
    assert(trial.moving(120)>dep.moving(120) && trial.moving(120,300)<trial.moving(120));
    // The estimated length of the current stop affects the clock,
    // without turning an extended wait into permanent rest.
    assert(trial.moving(600,600)>.5f && trial.moving(600,600)<trial.probability);
    DepartureClock clock;
    for(float seen:{0.f,120.f,300.f,3600.f}){
        clock.prepare(trial,seen);
        for(int i=1;i<=MotionLaw::Cells;++i){
            auto u=MotionLaw::normal(i);float seconds=clock.wait[i];
            assert(seconds<=clock.wait[i-1]);
            if(std::isfinite(seconds))assert(fabsf(trial.moving(seconds,seen)-(1-u))<.0001f);
            else assert(1-u>=trial.moving(86400,seen));
        }
    }
    clock.prepare(dep,0);
    assert(fabsf(clock.wait[MotionLaw::Half]+300*logf(.375f))<.01f);
    Journey j;j.filter.reset();
    j.filter.update({1,{250,0},{0,0},3});
    assert(j.query(120));auto narrow=j.law.paths[0].high;
    j.fan.departure=dep;
    assert(j.query(120) && j.pose.v==0);
    float mass=0,high=0;
    for(unsigned i=0;i<j.law.n;++i){
        auto& p=j.law.paths[i];mass+=p.mass;high=std::max(high,p.high);
        for(int k=0;k<j.law.N;++k)assert(p.x[k]<=p.x[k+1] && p.law.mass(k)>=-1e-6f);
    }
    assert(mass>.99f && mass<1.01f && high>narrow+1000);
    assert(j.query(600));
    assert(j.query(120) && j.pose.v==0 && j.law.n>=2);
    j.fan.departure=trial;
    assert(j.query(180) && j.pose.v>0);
    float v=j.pose.v;
    j.fan.observedStand=300;
    assert(j.query(180) && j.pose.v==0);
    j.fan.observedStand=0;
    assert(j.query(180) && j.pose.v==v);
    assert(j.query(180,6,{{2000,0},18,true}) && j.pose.v==0);
}
void episodes(){
    // One uninterrupted time coordinate for running, braking, waiting
    // and recovering. Repaint frequency cannot change a sampled incident.
    EpisodeNoise model{200,80,.5f};
    auto sampled=model.draw(.1f);
    RunningRestriction clock;
    auto first=sampled.onset,delay=sampled.leg(400,20,clock);
    assert(first>0 && delay>40 && !sampled.leg(100,20,clock));
    auto still=clock.at(first+50);
    assert(!still.rate && still.progress==clock.at(first+55).progress);
    assert(clock.at(first-1).rate==1 && clock.at(400+delay).rate==1);
    assert(fabsf(clock.at(400+delay).progress-400)<.001f);
    float previous=0;
    for(int t=1;t<=700;++t){
        auto a=clock.at(t);
        assert(a.progress>=previous-.0001f && a.rate>=0 && a.rate<=1);
        assert(fabsf(a.rate-clock.at(t-1).rate)*20<=.5001f);
        previous=a.progress;
    }
    auto shortLeg=model.draw(.1f);
    assert(!shortLeg.leg(10,20,clock) && shortLeg.onset==first-10);
    auto loss=shortLeg.leg(15,20,clock);
    assert(loss>0 && clock.depth<1 && fabsf(clock.at(15+loss).progress-15)<.001f);
    assert(!std::isfinite(model.draw(.6f,.2f).onset));
    Journey j,base;j.fan.episodes={900};
    for(float t:{0,1,10,30,120,240,600,120}){
        assert(j.query(t) && base.query(t));
        for(unsigned i=0;i<j.law.n;++i){
            auto& p=j.law.paths[i];
            for(int k=0;k<j.law.N;++k)assert(p.x[k]<=p.x[k+1] && p.law.mass(k)>=-1.e-6f);
        }
        if(t==0)assert(j.pose.p.x==base.pose.p.x);
        if(t==240)assert(j.law.paths[0].low<base.law.paths[0].low);
    }
    // Large position uncertainty can collapse successive ranks onto
    // the same slow tail. A plateau must stay sorted at float precision.
    for(float speed:{1.23f,7.85f,18.3f,56.9f}){
        Journey train;train.filter.reset();
        train.filter.update({1,{250,0},{speed,0},17});
        train.fan.episodes={900};
        for(int t=3;t<=750;t+=7){
            assert(train.query(t));
            for(unsigned k=0;k<train.law.n;++k){
                auto& p=train.law.paths[k];assert(std::is_sorted(p.x,p.x+MotionLaw::Cells+1));
            }
        }
    }
    // The range-rate likelihood sees both moving and held trajectories.
    float slow=100,fast=0;
    assert(j.fan.condition(j.filter,241,j.law,[&](auto,float,float,float v,const auto&){
        slow=std::min(slow,v);fast=std::max(fast,v);return 1.f;
    }));
    assert(slow==0 && fast==25);
    // A weak range-rate preference for low speed shifts progress even
    // without a position fix. A stronger running observation can undo it.
    j.fan.departure=departureTrial();j.fan.forgetEvidence();
    auto progress=[&](){assert(j.query(240));return j.pose.p.x;};
    auto observe=[&](float tilt){
        assert(j.fan.condition(j.filter,241,j.law,[&](auto,float,float,float v,const auto&){
            return expf(tilt*v/25);
        }));
        return progress();
    };
    float prior=progress();
    assert(observe(-.1f)<prior);
    assert(observe(.4f)>prior);
    // Strong evidence for a hold must move both the marker and its
    // speed off the original cruising rank. A later vote can undo it.
    float held=observe(-16);
    assert(held<prior && j.pose.v<1);
    assert(j.query(240) && j.pose.p.x==held && j.pose.v<1);
    assert(observe(18)>prior && j.pose.v>24);
}
void rolling(){
    Journey j;
    j.filter.reset();j.filter.update({1,{250,0},{0,0},3});
    j.fan.departure=departureTrial();j.fan.episodes=searchCycle;
    RollingTrace trace;
    auto apply=[&](){return j.fan.roll(j.filter,1,trace);};
    // Sum both travel directions. At rest the digitisation direction of
    // the track can put the leading marker on either side of the fix.
    auto progress=[&](){
        assert(j.query(120));float away=0;
        for(unsigned i=0;i<j.law.n;++i){
            auto& p=j.law.paths[i];away+=p.mass*(1-p.below(100-j.axes[i].s));
        }
        return away/j.law.total;
    };
    auto prior=progress();
    trace.add(1000,1,1);
    assert(!apply() && progress()==prior);
    for(unsigned i=1;i<=20;++i)trace.add(1000+3000*i,2,-1);
    assert(apply());
    auto quiet=progress();
    assert(quiet<prior && !apply() && progress()==quiet);
    for(unsigned i=21;i<=40;++i)trace.add(1000+3000*i,3,1);
    assert(apply());
    auto running=progress();
    assert(running>prior && running>.5f);
    // A redraw, an earlier forecast and a new graph use the same samples.
    assert(j.query(60) && progress()==running);
    j.fan.clear();assert(apply() && progress()==running);
    trace.clear();assert(!apply() && progress()==prior);
    // Use a moving train with brake, stand and restart trajectories.
    Journey train;train.fan.episodes=searchCycle;
    auto update=[&](){return train.fan.roll(train.filter,1,trace);};
    auto locate=[&](){assert(train.query(120));return train.pose.p.x;};
    float cruise=locate();
    for(unsigned i=20;i<=40;++i)trace.add(1000+3000*i,6,-1);
    assert(update());
    float held=locate();
    assert(held<cruise && train.pose.v<1);
    // Older range evidence still enters its own grid. Its arrival order
    // relative to the motion packet must leave the joint result unchanged.
    auto radio=[&](){return train.fan.condition(train.filter,91,train.law,
        [](auto,float,float,float v,const auto&){return 1+v/25;});};
    assert(radio());float joint=locate();
    assert(joint>held);
    train.fan.clear();assert(radio() && update() && locate()==joint);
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
int main(){rangeEvidence();motion();evidence();rejoin();departure();episodes();rolling();frontier();std::puts("Rail fan: fork, merge, time, coverage, receiver and branch budgets passed.");}
