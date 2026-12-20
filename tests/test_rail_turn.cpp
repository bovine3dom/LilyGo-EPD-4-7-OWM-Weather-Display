// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/rail_activity.hpp"
#include <cassert>
#include <cstdio>

using namespace ridebook;
using Direction=TurnModel::Direction;
static Direction circle(float from,float to){
    float angle=(from+to)/200; // clockwise, 100 m radius
    return {sinf(angle),cosf(angle)};
}
static void geometry(){
    TurnModel m;
    auto straight=[](float,float){return Direction{0,1};};
    auto terminal=[](float a,float b){return Direction{0,a+b>100?-1.f:1.f};};
    auto gap=[](float,float){return Direction{0,0};};
    assert(m.predict(10,110,straight)==0 && m.predict(10,110,terminal)==0);
    assert(m.predict(50,50,circle)==0 && std::isnan(m.predict(0,20,gap)));
    // Cross north, the angle branch cut and more than a full turn.
    for(float a:{-25.f,300.f,600.f})for(float d:{50.f,-50.f,680.f})
        assert(fabsf(m.predict(a,a+d,circle)-d*.5729578f)<.001f);
}
static void confidence(){
    TurnModel m;
    TurnObservation t{UINT32_MAX-1499,1500,12,.1f,.12f,.04f};
    assert(t.valid() && fabsf(t.seconds()-3)<.00001f);
    auto a=m.likelihood(t);
    assert(a.ratio(12)>a.ratio(0) && a.ratio(0)>a.ratio(-12) && a.ratio(-12)>0);
    assert(a.ratio(NAN)==1);
    auto contrast=[](TurnModel::Likelihood l){return l.ratio(12)/l.ratio(-12);};
    for(float TurnObservation::*field:{&TurnObservation::tiltDeg,&TurnObservation::accelRms,&TurnObservation::gapS}){
        auto weak=t;weak.*field=20;
        assert(contrast(m.likelihood(weak))<contrast(a) && contrast(m.likelihood(weak))>1);
    }
    t.extraSigmaDeg=90;
    assert(contrast(m.likelihood(t))<contrast(a) && contrast(m.likelihood(t))>1);
    t.extraSigmaDeg=-1;assert(!t.valid());t.extraSigmaDeg=0;
    t.accelRms=NAN;assert(t.valid() && m.likelihood(t).trust<a.trust);
    t.end=t.start+250;assert(m.likelihood(t).weight<a.weight);
    t.end=t.start;assert(!t.valid());
    t.end=t.start+3000;t.rightDeg=NAN;assert(!t.valid());
}
static void phases(){
    RunKey train{1,20261214};
    PositionDensity start,end;
    start.add(train,100,10,.5f,false);start.add(train,100,10,.5f,true,true);
    end.add(train,160,10,.5f,false);end.add(train,100,10,.5f,true,true);
    TurnStart t;assert(t.take(start,train));
    TurnModel m;
    TurnObservation s{100,3100,34.38f,.1f,.12f,.04f};
    PositionFactor f(0);
    assert(t.score(end,s,m,circle,f));
    auto turn=f.score;
    // A broad but stationary platform footprint rotates by exactly zero.
    for(int i=0;i<MotionLaw::Cells;++i){
        assert(turn.phase[0][i]>turn.phase[1][i]);
        assert(turn.phase[1][i]==turn.phase[1][0]);
    }
    s.rightDeg=0;
    assert(t.score(end,s,m,circle,f));
    PhasePosterior p;p.prior(.5f);
    for(int i=0;i<8;++i)p.condition(turn);
    assert(p.probability(true)>0 && p.probability(true)<.01f);
    for(int i=0;i<12;++i)p.condition(f.score);
    assert(p.probability(true)>.5f);
    m.power=0;assert(!t.score(end,s,m,circle,f));
    m.power=1;end.partial=true;
    assert(!t.score(end,s,m,circle,f) && !t.take(end,train));
    start.add(train,160,10,.5f,false);
    assert(!t.take(start,train));
}
static void evolving(){
    PhasePosterior p;p.prior(.7f);
    PhaseLikelihood gps,turn;
    for(int i=0;i<MotionLaw::Cells;++i){
        gps.phase[0][i]=1+.1f*i;
        turn.phase[0][i]=i==17?10:.01f;
    }
    p.condition(gps);auto seed=p;
    assert(!p.diffuse(seed,.2f));
    p.condition(turn);
    float before=p.law(0).mass(17),odds=p.probability(true),evidence=p.logGain();
    assert(!p.diffuse(seed,0));
    assert(p.diffuse(seed,.01f) && p.law(0).mass(17)<before);
    assert(p.law(0).mass(18)>p.law(0).mass(19));
    assert(p.probability(true)==odds && p.logGain()==evidence);
    for(int i=0;i<80;++i)p.diffuse(seed,.5f);
    for(int i=0;i<MotionLaw::Cells;++i){
        assert(p.law(0).mass(i)>0 && fabsf(p.law(0).mass(i)-seed.law(0).mass(i))<1e-5f);
        assert(p.law(1).mass(i)==seed.law(1).mass(i));
    }
    float gain=p.probability(true);
    for(int i=0;i<MotionLaw::Cells;++i)gain+=p.probability(false)*seed.law(0).mass(i)*turn.phase[0][i];
    assert(fabsf(gain-p.condition(turn))<1e-4f);
}
static void reverse(){
    // The highest cell index moves the farthest, even on a reversed chain.
    RunKey train{1,20261214};
    PositionDensity start,end;
    float a[MotionLaw::Cells+1],b[MotionLaw::Cells+1];
    for(int j=0;j<=MotionLaw::Cells;++j){a[j]=200-j;b[j]=200-4*j;}
    start.project(train,a,{},1,-1,false,false);
    end.project(train,b,{},1,-1,false,false);
    TurnStart t;assert(t.take(start,train));
    TurnObservation s{0,3000,-41,.1f,.12f,.04f};
    PositionFactor f(0);
    assert(t.score(end,s,TurnModel{},circle,f));
    auto& l=f.score.phase[0];assert(l[0]<l[12] && l[12]<l[23]);
    // Expanding a confidence interval backward cannot manufacture a turn.
    assert(t.take(end,train) && t.score(start,s,TurnModel{},circle,f));
    for(auto x:f.score.phase[0])assert(x==1);
    start.clear();start.add(train,100,10,1,false);
    assert(!t.score(start,s,TurnModel{},circle,f));
}
static void activity(){
    ActivityNoise noise;
    CarriageSample sample{{100,3100,0,.1f,.1f,.04f},.012f,.02f};
    assert(sample.valid());
    auto quiet=noise.likelihood(sample);
    assert(quiet.ratio(0)>1 && quiet.ratio(30)<1 && quiet.ratio(30)>0);
    sample.vibration=.1f;
    auto moving=noise.likelihood(sample);
    assert(moving.ratio(0)<1 && moving.ratio(30)>1);
    sample.horizontal=.31f;
    auto ramp=noise.likelihood(sample);
    assert(ramp.cell({1,0},{3,0})==ramp.cell({3,0},{1,0}));
    assert(ramp.ratio(2,2)>ramp.ratio(2,0));
    sample.span.tiltDeg=45;
    auto hand=noise.likelihood(sample);
    assert(hand.ratio(30)>1 && hand.ratio(30)<moving.ratio(30));
    sample.vibration=NAN;
    assert(sample.valid() && noise.likelihood(sample).ratio(0)==1);
    sample.horizontal=NAN;assert(!sample.valid());
}
int main(){
    geometry();confidence();phases();evolving();reverse();activity();
    puts("Rail turns: winding, reversal, gaps, handling, phases and recovery passed.");
}
