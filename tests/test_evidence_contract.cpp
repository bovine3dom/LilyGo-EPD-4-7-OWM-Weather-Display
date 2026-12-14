// SPDX-License-Identifier: GPL-3.0-only
// Exercise the live observation laws without a timetable, SD image or GPS log.
#include "../tools/ridebook/position_factor.hpp"
#include "../tools/ridebook/portal_factor.hpp"
#include "../tools/ridebook/phone_orbits.hpp"
#include <cassert>
#include <cstdio>

using namespace ridebook;
static void recovery(){
    for(unsigned strong:{0,1}){
        PhasePosterior state;state.prior(.25f);
        PhaseLikelihood a,b;
        for(int i=0;i<MotionLaw::Cells;++i){
            a.phase[strong^1][i]=.25f;
            b.phase[strong][i]=.25f;
        }
        // The odds exceed the float range. The weaker phase must still
        // project onto the railway so that a later fix can score it.
        for(int i=0;i<90;++i)state.condition(a);
        assert(state.probability(strong)==1 && state.probability(strong^1)>0);
        for(int i=0;i<90;++i)state.condition(b);
        assert(fabsf(state.probability(true)-.25f)<.0001f);
        assert(fabsf(state.logGain()-90*logf(.25f))<.001f);
        PhasePosterior fixed;fixed.prior(strong^1);
        fixed.condition(a);
        assert(fixed.probability(strong)==0); // a structural exclusion
    }
}
static void weak(){
    RunKey key{1,20261214};
    RideSession trip;
    trip.coast.n=trip.service.candidates=1;
    trip.coast.keys[0]=key;
    auto& state=*trip.joint.get(key,.5f);
    PhaseLikelihood panel;
    for(auto& row:panel.phase)for(auto& x:row)x=1.0005f;
    // Each observation changes the train score by less than half a rank unit.
    for(int i=0;i<1000;++i)state.condition(panel);
    assert(trip.ranked(key,1000)==700 && state.probability(true)==.5f);
    float gain=state.logGain();
    assert(state.condition({})==1 && state.logGain()==gain);
    // Catch a binary vote, corrupted input or a broken likelihood formula
    // before it changes even the first phase.
    panel.phase[0][0]=10;
    for(float bad:{0.f,-1.f,INFINITY,NAN}){
        panel.phase[1][MotionLaw::Cells-1]=bad;
        assert(!panel.valid() && state.condition(panel)==1);
        assert(state.logGain()==gain && state.probability(true)==.5f);
        assert(state.law(0).at(1)==MotionLaw::normal(1));
    }
}
static void product(){
    // Integrate an independent reference over both phases and all cells.
    // The result must match both the conditional laws and the train score.
    PhaseLikelihood a,b;
    double mass[2][MotionLaw::Cells],phase[2]{};
    for(int p=0;p<2;++p)for(int i=0;i<MotionLaw::Cells;++i){
        a.phase[p][i]=.2f+.1f*i+.5f*p;
        b.phase[p][i]=3.2f-.1f*i-.8f*p;
        mass[p][i]=(p?.25:.75)*MotionLaw{}.mass(i)*a.phase[p][i]*b.phase[p][i];
        phase[p]+=mass[p][i];
    }
    assert(a.valid() && b.valid());
    for(bool reverse:{false,true}){
        PhasePosterior state;state.prior(.25f);
        state.condition(reverse?b:a);state.condition(reverse?a:b);
        double total=phase[0]+phase[1];
        assert(fabs(state.logGain()-log(total))<1e-5);
        for(int p=0;p<2;++p)for(int i=0;i<MotionLaw::Cells;++i){
            double actual=state.probability(p)*state.law(p).mass(i);
            assert(fabs(actual-mass[p][i]/total)<1e-6);
        }
    }
}
static void tuning(){
    RunKey train{1,20261214};
    PositionDensity d;
    d.add(train,100,0,.5f,true);d.add(train,600,0,.5f,true,true);
    auto fix=[&](float radius,float power){
        RideSession s;s.pin(train);
        PositionFactor f(PositionNoise::android(radius),power);
        assert(f.evaluate(d,train,[](float x){return 90000+(x-100)*(x-100);}));
        assert(f.score.valid());
        float gain=f.apply(s,123,1000);
        assert(fabsf(gain-f.marginal)<1e-5f);
        return s.joint.find(train)->probability(true);
    };
    float full=fix(300,1),weak=fix(300,.25f);
    assert(full>0 && full<weak && weak<.5f && fix(300,0)==.5f);
    assert(full<fix(3000,1) && fix(3000,1)<.5f);
    PositionNoise position;
    float weight=position.power(2);position.memoryS*=2;
    assert(position.power(2)<weight && weight<position.power(20));

    // At 300 km/h the expected position ten seconds earlier is 833 m
    // behind. Older Doppler constrains travel; unknown speed leaves it broad.
    PositionFactor lag(10);
    CellSpeeds::Moment train{300/3.6f,1};
    auto near=lag.previous(train,1,train.mean),far=lag.previous(train,10,train.mean);
    assert(fabsf(far.mean-833.3333f)<.01f && far.variance>near.variance);
    assert(far.variance<lag.previous(train,10,NAN).variance);
    assert(lag.previous(train,10,70).mean<far.mean);
    lag.noise.lagAcceleration*=2;assert(lag.previous(train,10,train.mean).variance>far.variance);

    // An explicit empty sky is weak evidence for a bore. Missing reports
    // are neutral. A second report from the same carriage has less weight.
    RailRadio rf;RadioNoise radio;
    assert(!rf.sample(0,0,0,0,0,0,0) && !rf.count());
    assert(rf.sample(1000,0,1,0,0,0,0,0,radio));
    auto contrast=[](RadioSample r){return r.likelihood(1,0)/r.likelihood(0,1);};
    float first=contrast(rf.latest());assert(std::isfinite(first) && first>1);
    assert(rf.sample(6000,0,1,0,0,0,0,0,radio));
    assert(contrast(rf.latest())>1 && contrast(rf.latest())<first);
    radio.power=0;
    assert(rf.sample(11000,0,1,0,0,0,0,0,radio) && contrast(rf.latest())==1);
    pixel::RangeNoise ranges;
    float raw=ranges.weight(2);ranges.seconds*=2;
    assert(ranges.weight(2)<raw && raw<ranges.weight(20));
    ranges.power=0;assert(ranges.weight(-1)==0);
}
int main(){
    recovery();weak();product();tuning();
    puts("Soft evidence: phase recovery, accumulated odds, joint product and tuning passed.");
}
