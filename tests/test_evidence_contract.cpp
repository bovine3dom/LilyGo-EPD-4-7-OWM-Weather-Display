// SPDX-License-Identifier: GPL-3.0-only
// Exercise the live observation laws without a timetable, SD image or GPS log.
#include "../tools/ridebook/position_factor.hpp"
#include "../tools/ridebook/rail_clock.hpp"
#include "../tools/ridebook/rail_activity.hpp"
#include "../firmware/atlas_pro/src/phone_rolling.h"
#include "../tools/ridebook/discovery_noise.hpp"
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
// A service likelihood can distinguish this train from another without
// distinguishing any of its positions. A late position must stay precise.
static void timing(){
    RunTiming state;
    state.prior(.25f);
    PhaseLikelihood flat;
    for(auto& row:flat.phase)std::fill_n(row,MotionLaw::Cells,.8f);
    assert(state.conditionAt(flat,1000)==.8f && !state.constrained);
    auto phase=flat;std::fill_n(phase.phase[1],MotionLaw::Cells,.81f);
    state.conditionAt(phase,UINT32_MAX-1);
    assert(state.constrainedAfter(UINT32_MAX-2) && !state.constrainedAfter(0));
    state.conditionAt({},10);
    assert(state.lastContrast==UINT32_MAX-1);
    auto weak=flat;weak.phase[0][0]=std::nextafter(.8f,1.f);
    state.conditionAt(weak,0);
    assert(state.constrainedAfter(UINT32_MAX) && state.lastContrast==0);
    state.conditionAt(phase,UINT32_MAX-5);
    weak.phase[0][0]=NAN;
    state.conditionAt(weak,20);
    assert(state.lastContrast==0);
    RunTiming fixed;fixed.prior(0);
    fixed.conditionAt(phase,100);
    assert(!fixed.constrained);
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
static void sharedPace(){
    SharedPace model{.4f};
    float p=model.probability(600);
    assert(model.probability(0)==0 && model.probability(1)<p && p<model.probability(1800));
    // Two co-located services with distinct timing. The common regime
    // returns a fraction of the prior mass. It preserves the total.
    auto weight=[&](float a,float b,float w){
        float total=a*w+b*(1-w);
        float x=expf(model.mix(p,logf(a),logf(total)));
        float y=expf(model.mix(p,logf(b),logf(total)));
        assert(fabsf(w*x+(1-w)*y-total)<1.e-6f);
        return w*x/total;
    };
    float cold=weight(.001f,.8f,.55f);
    assert(cold>.1f && cold<.55f && weight(.8f,.001f,cold)>.55f);
    // Pure track evidence survives even after a long gap.
    assert(model.mix(p,-16,-16)==-16 && model.mix(p,0,0)==0);
}
static void motionAccuracy(){
    using Q=field::MotionQuality;
    assert(!Q::encode(NAN) && !Q::encode(-1) && Q::encode(0)==1);
    for(int i=1;i<=255;++i)assert(Q::encode(Q::sigma(i))==i);
    for(float x:{.003f,.06f,1.f,7.23f,90.f,180.f})assert(Q::sigma(Q::encode(x))>=x);
    assert(Q::encode(400)==255);
    PositionNoise base;base.course.weight=.5f;
    Q q{Q::encode(8),Q::encode(65)};
    auto noisy=base.forMotion(q);
    assert(base.forMotion({}).speedMps==base.speedMps);
    assert(noisy.speedMps>8 && noisy.course.weight>0 && noisy.course.weight<base.course.weight);
    assert(base.motion.alignment(q,2)<base.motion.alignment(q));
    // A broad observation still changes the odds of two speeds. A
    // precise observation in the other direction can reverse the odds.
    auto ratio=[](PositionNoise n,float speed){
        return n.speedLikelihood(speed,{30,1})/n.speedLikelihood(speed,{20,1});
    };
    float odds=ratio(noisy,30);
    assert(1<odds && odds<ratio(base,30) && odds*ratio(base,20)<1);
    StandFilter exact,uncertain;
    exact.observe(100,0,0,0,12);
    uncertain.observe(100,0,0,0,12,{},q);
    assert(uncertain.probability>StandNoise{}.stationary && uncertain.probability<exact.probability);
    uncertain.observe(200,20,0,0,12);
    assert(uncertain.probability<StandNoise{}.stationary);
    MobilityNoise mobility;
    float walk=mobility.evidence(NAN,5,1.4f,q);
    assert(walk<0 && walk>mobility.evidence(NAN,5,1.4f));
    assert(walk+mobility.evidence(NAN,5,30,q)>0);
    base.motion={0,0};
    assert(base.forMotion(q).speedMps==base.speedMps && base.forMotion(q).course.weight==base.course.weight);
}
static void rolling(){
    RollingNoise noise;
    assert(noise.ratio(0,0)==1 && noise.ratio(0,30)==1);
    auto support=[&](float score){
        PhaseLikelihood row;
        for(int i=0;i<MotionLaw::Cells;++i){
            row.phase[0][i]=noise.ratio(score,0);
            row.phase[1][i]=noise.ratio(score,20);
        }
        return row;
    };
    PhasePosterior state;state.prior(.5f);
    state.condition(support(.1f));
    float weak=state.probability(true);
    assert(.5f<weak && weak<.51f);
    for(int i=0;i<40;++i)state.condition(support(-1));
    float quiet=state.probability(true);
    assert(quiet>0 && quiet<.001f);
    for(int i=0;i<42;++i)state.condition(support(1));
    assert(state.probability(true)>weak);
    assert(noise.ratio(1,0)<noise.ratio(1,3) && noise.ratio(1,3)<noise.ratio(1,10));
    // Retry an acknowledged quiet interval in a later, larger packet.
    // The duplicate keeps its phone time, even with a different BLE delay.
    badge::phone::RollingHistory seen;
    badge::phone::RollingBatch batch;
    batch.count=1;batch.end=6000;batch.phoneEnd=4000;batch.scores[0]=-12;
    state.prior(.5f);
    auto apply=[&](uint32_t start,uint32_t end,float score){
        assert(end-start==3000);
        state.condition(support(score));return true;
    };
    assert(seen.each(batch,apply)==1);
    float stopped=state.probability(true);
    assert(stopped<.5f && stopped>.49f);
    batch.end+=123;
    assert(!seen.each(batch,apply) && state.probability(true)==stopped);
    batch.count=2;batch.end+=3000;batch.phoneEnd+=3000;batch.scores[1]=19;
    assert(seen.each(batch,apply)==2 && state.probability(true)>.5f);
    noise.power=0;assert(noise.ratio(1,30)==1);
}
// The search clock can receive several packets after the latest satellite
// burst. Reconstruct the same history on replacement geometry, once.
static void rollingSearch(){
    RollingTrace trace;
    RollingRanks<1> ranks;
    auto read=[&](){
        return trace.drain(ranks.cursor,[&](uint32_t end,uint32_t request,float score){
            assert(request==1 || request==2);
            return ranks.add(end/1000.f,score,[](unsigned root,auto vote){
                assert(!root);vote(0,0);vote(1,20);
            });
        });
    };
    auto odds=[&](float t){return expf(ranks.weight(t)*(ranks.log(0,1)-ranks.log(0,0)));};
    trace.add(3000,1,.05f);
    assert(read() && odds(2)==1 && odds(3)>1 && odds(3)<1.02f);
    for(unsigned i=2;i<=41;++i)trace.add(i*3000,1,-1);
    assert(read());
    float quiet=odds(123);
    assert(quiet>0 && quiet<.01f && odds(243)>quiet && odds(243)<1);
    assert(!read() && odds(123)==quiet);
    for(unsigned i=42;i<=81;++i)trace.add(i*3000,2,1);
    assert(read() && odds(243)>1);
    float recovered=odds(243);
    ranks.clear();
    assert(read() && odds(243)==recovered);
    trace.clear();
    assert(!trace.current(ranks.cursor));
    for(unsigned i=1;i<=220;++i)trace.add(i*3000,i,.125f);
    unsigned last=20;
    assert(trace.drain(ranks.cursor,[&](uint32_t t,uint32_t r,float s){
        assert(++last==r && t==r*3000 && s==.125f);return true;
    }) && last==220);
    // Expand the service bank midway through a rebuild. A live packet
    // can arrive while a different clock still needs older intervals.
    trace.clear();trace.add(3000,1,.25f);trace.add(6000,2,.5f);
    trace.prepare(true);
    unsigned applications[3]{};
    auto apply=[&](unsigned width){
        return trace.resume(width,[&](uint32_t t,uint32_t r,float,unsigned first){
            assert(r*3000==t && r<=3 && first<width);
            for(unsigned k=first;k<width;++k){
                assert(!(applications[r-1]&(1u<<k)));
                applications[r-1]|=1u<<k;
            }
            return true;
        });
    };
    assert(apply(2) && trace.pending() && applications[0]==3);
    trace.add(9000,3,-.25f,2);applications[2]=3;
    trace.prepare(false);
    assert(apply(4) && apply(4) && apply(4) && !apply(4) && !trace.pending());
    for(unsigned mask:applications)assert(mask==15);
}
static void disruption(){
    // One track, two speeds. The same interruption hypothesis contributes
    // to the phase likelihood and to the marginal for the next measurement.
    RunKey train{1,20261214};PositionDensity d;
    d.add(train,100,0,.5f,true);d.add(train,100,0,.5f,true,true);
    Disruption state{.08f};
    assert(state.predict(1000)==.08f && !state.interruption(0));
    CellSpeeds v;v.disruption=state.predict(1000);v.interruption=state.interruption(600);
    for(auto& c:v.cells[0])c={20,0};
    auto m=v.moment(0,0);
    assert(m.mean>19 && m.mean<20 && fabsf(m.variance-m.mean*(20-m.mean))<.001f);
    auto reading=[&](float speed,float power){
        PositionFactor f(7,power);
        assert(f.evaluate(d,train,[](float){return 0.f;},&v,speed));
        return f;
    };
    auto stop=reading(0,1),weak=reading(0,.1f),moving=reading(20,1),ignored=reading(20,0);
    assert(stop.marginal<weak.marginal && weak.marginal<1);
    assert(stop.disrupted>stop.marginal*v.disruption && moving.disrupted<moving.marginal*v.disruption);
    assert(fabsf(ignored.disrupted/ignored.marginal-v.disruption)<1.e-6f);
    state.condition(1000,stop.disrupted,stop.marginal,0);
    auto high=state.posterior;
    state.condition(1000,moving.disrupted,moving.marginal,0);
    assert(high==state.posterior && high>state.predict(601000) && state.predict(601000)>state.base);
    v.disruption=state.predict(601000);
    moving=reading(20,1);
    state.condition(601000,moving.disrupted,moving.marginal,0);
    assert(state.posterior<state.base && state.predict(1201000)>state.posterior);
    v.disruption=v.slowTail=.08f;v.dependence=.6f;v.interruption=0;
    for(auto& row:v.cells)for(int k=0;k<MotionLaw::Cells;++k)
        row[k]={MotionLaw::normal(k)<.08f?0.f:20.f,1.f};
    ignored=reading(0,0);stop=reading(0,1);moving=reading(20,1);
    assert(fabsf(ignored.disrupted/ignored.marginal-.08f)<1.e-6f);
    assert(stop.disrupted>stop.marginal*.08f && moving.disrupted<moving.marginal*.08f);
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
    auto badge=PositionNoise::onboard();
    assert(badge.power(1)>0 && badge.power(1)<position.power(1));
    assert(badge.power(90)>.99f && badge.power(INFINITY)==1.f);
    auto split=badge;split.speedMemoryS=6;
    for(float gap:{.001f,1.f,30.f,INFINITY}){
        auto n=split.forGap(gap);
        assert(n.power(gap)==badge.power(gap));
        assert(fabsf(n.speedPower*n.power(gap)-position.power(gap))<1e-6f);
    }
    assert(badge.forGap(1).speedPower==1 && split.forGap(INFINITY).speedPower==1);
    // A lateral residual is weaker evidence against a route on the badge.
    // The same residual from the phone keeps its original weight.
    PositionFactor local(5,1,badge),phone(5,1,position);
    assert(phone.likelihood(400)>0 && phone.likelihood(400)<local.likelihood(400));
    assert(local.likelihood(400)<local.likelihood(0));
    float weight=position.power(2);position.memoryS*=2;
    assert(position.power(2)<weight && weight<position.power(20));

    // At 300 km/h the expected position ten seconds earlier is 833 m
    // behind. Older Doppler constrains travel; unknown speed leaves it broad.
    PositionFactor lag(10);
    CellSpeeds::Moment fast{300/3.6f,1};
    auto near=lag.previous(fast,1,fast.mean),far=lag.previous(fast,10,fast.mean);
    assert(fabsf(far.mean-833.3333f)<.01f && far.variance>near.variance);
    assert(far.variance<lag.previous(fast,10,NAN).variance);
    assert(lag.previous(fast,10,70).mean<far.mean);
    lag.noise.lagAcceleration*=2;assert(lag.previous(fast,10,fast.mean).variance>far.variance);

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
    // A precise old position cannot determine all subsequent movement.
    auto motion=RailCovariance{100,0,1}.after(212,9);
    auto shared=motion.correlation(1455,9);
    assert(shared>0 && shared<motion.correlation(10,9) && motion.correlation(0,9)==1);
    assert(motion.correlation(1455,12)<shared);
    PositionFactor old(10);
    assert(old.evaluate(d,train,[](float x){return (x-100)*(x-100);}));
    float before=old.score.phase[0][0];
    old.retain(shared);
    assert(old.score.phase[0][0]<before && old.score.phase[0][0]>old.score.phase[1][0]);
    RideSession s;s.pin(train);
    assert(fabsf(old.apply(s,123,1000)-old.marginal)<1e-5f);
    pixel::RangeNoise ranges;
    float raw=ranges.weight(2);ranges.seconds*=2;
    assert(ranges.weight(2)<raw && raw<ranges.weight(20));
    ranges.power=0;assert(ranges.weight(-1)==0);
    // Forecast quality belongs to each satellite and epoch.
    auto good=ranges.forecastSigma(0,1);
    assert(ranges.forecastSigma(3,1)>good && ranges.forecastSigma(0,5)>good);
    ranges.forecastScale*=2;assert(ranges.forecastSigma(0,1)>good);
    ranges.clockDrift=0;assert(ranges.forecastSigma(0,1)==ranges.forecastSigma(0,5));
}
static void receptionLearning(){
    // Same sequence of empty skies on a train with clear, uncertain,
    // covered or absent surface mapping. Cross the device tick wrap.
    RailRadio weak,partial,dark,strong,fixed;
    RadioNoise m,off;off.priorLooks=0;
    uint32_t t=UINT32_MAX-9000;
    for(int i=0;i<180;++i,t+=5000){
        auto empty=[&](RailRadio& rf,float open,RadioNoise model){
            assert(rf.sample(t,0,1,7,0,0,0,0,model,open));
            assert(rf.latest().contrast>0);
            if(!i)assert(rf.latest().contrast==m.signal(0,0,0,0));
        };
        empty(weak,1,m);empty(partial,.5f,m);empty(dark,0,m);empty(fixed,1,off);
        // A position solution teaches reception without adding duplicate
        // location evidence. Independent receivers learn different rates.
        assert(!strong.sample(t,0,1,10,9,8,1,0,m,1) && strong.count()==0);
    }
    assert(!dark.surface().looks && !fixed.surface().looks);
    assert(dark.latest().contrast==fixed.latest().contrast);
    assert(weak.latest().contrast<partial.latest().contrast && partial.latest().contrast<dark.latest().contrast);
    assert(weak.surface().looks==4*partial.surface().looks && weak.surface().looks<60);
    assert(strong.sample(t,0,1,7,0,0,0,0,m,0) && strong.latest().contrast>dark.latest().contrast);
    // Same new anchor at a portal, same valid blackout. A normally
    // clear receiver should move more mass into the tunnel.
    RailPortals map;
    RailPortals::End ends[]={{2000,RailPortals::Open},{4000,RailPortals::Bore}};
    assert(map.bind(ends,2));
    auto inside=[&](RailRadio receiver){
        if(receiver.latest().at!=t)assert(receiver.sample(t,0,1,7,0,0,0,0,m,0));
        assert(receiver.sample(t+5000,0,1,7,0,0,0,0,m,0));
        ReceptionLaw screen;PhaseLikelihood panel;MotionPosterior law;
        PortalFactor::score(panel.phase[0],screen,0,receiver.latest(),map,0,[](float z){
            Forecast f;f.ok=true;f.dir=1;f.chain=2000+300*z;return f;
        });
        law.condition(panel.phase[0]);
        return 1-law.at(MotionLaw::Half);
    };
    float weakEntry=inside(weak),clearEntry=inside(strong);
    assert(.5f<weakEntry && weakEntry<clearEntry);
    printf("Dark survey at a portal: 0.5000 -> %.4f (weak reception), %.4f (clear reception)\n",
           weakEntry,clearEntry);
    // Both signs of evidence weaken on a nearly blind receiver. A
    // handful of positive reports can still reverse an earlier fade.
    auto trained=weak.surface();
    RadioNoise plain=m;plain.blankMix=0;
    for(int seen:{0,2}){
        auto a=trained,b=trained;
        float mixed=a.observe(t,0,seen,seen,0,0,m);
        float unmixed=b.observe(t,0,seen,seen,0,0,plain);
        assert(mixed*unmixed>0 && fabsf(mixed)<fabsf(unmixed));
    }
    float learned=weak.surface().looks;
    weak.interrupt();
    assert(!weak.sample(t,0,0,0,0,0,0,0,m,1) && weak.surface().looks==learned);
    assert(!weak.sample(t-30000,0,1,8,8,8,0,0,m,1) && weak.surface().looks==learned);
    assert(weak.sample(t,0,1,7,2,2,0,0,m,0));
    // A few recovered signals on this train now favour open track.
    assert(weak.latest().contrast<0 && m.signal(2,2,0,0)>0);
    assert(weak.surface().looks<learned && weak.surface().signals==0);
    float frozen=weak.latest().contrast;
    for(int i=1;i<=100;++i){
        assert(!weak.sample(t+i*5000,0,1,12,11,10,1,0,m,1));
        if(i==30)assert(weak.latest().contrast==frozen);
    }
    assert(weak.sample(t+505000,0,1,7,2,2,0,0,m,0) && weak.latest().contrast>0);
    // A long gap returns to the prior even on the same train.
    assert(weak.sample(t+72000000,0,1,7,2,2,0,0,m,0));
    assert(fabsf(weak.latest().contrast-m.signal(2,2,0,0))<1e-5f);
    weak.clear();assert(!weak.surface().looks && !weak.count() && !weak.available(t));
}
static void railIntegral(){
    PositionFactor f(12);
    auto numeric=[&](double a,double b,double across){
        constexpr int steps=65536;
        double total=0;
        for(int i=0;i<steps;++i){
            double s=a+(b-a)*(i+.5)/steps;
            double v=1+(s*s+across*across)/(f.variance*f.noise.tail);
            total+=1/(v*v);
        }
        return total/steps;
    };
    for(float side:{0.f,12.f,120.f}){
        for(float start:{-3000.f,-420.f,-210.f,-.1f,0.f,.1f,30.f,350.f,3000.f}){
            float end=start+420.f;
            double expected=numeric(start,end,side);
            assert(fabs(f.chord(start,end,side)/expected-1)<.0001);
            assert(fabs(f.chord(end,start,-side)/expected-1)<.0001);
        }
        // An internal cell edge can coincide with the peak of a good fix.
        // Moving it must preserve the evidence for a uniform prior.
        float whole=f.chord(-420,420,side);
        for(float split:{-419.f,-80.f,0.f,12.f,210.f,419.f}){
            float parts=(split+420)*f.chord(-420,split,side)+(420-split)*f.chord(split,420,side);
            assert(fabsf(parts/(840*whole)-1)<.00001f);
        }
        assert(f.chord(71,71,side)==f.likelihood(71*71+side*side));
        assert(fabsf(f.chord(2000,2000.01f,side)/f.likelihood(2000*2000+side*side)-1)<.0001f);
    }
}
static void passages(){
    PassageNoise timing;
    float shortLeg=timing.radius(300,.5f),longLeg=timing.radius(5400,.5f);
    assert(timing.likelihood(-800,longLeg)>0 && timing.likelihood(-800,shortLeg)==0);
    float late=timing.likelihood(3660,30);
    assert(late>0 && late<timing.likelihood(3600,30) && late>timing.likelihood(5400,30));
    assert(!timing.repeatOdds(0) && timing.repeatOdds(5)<timing.repeatOdds(600));
    assert(timing.repeatOdds(600)>timing.repeatOdds(86400));
    auto continuing=[&](float delay){return timing.continuation(100,3650,30,700,delay,30,false);};
    assert(continuing(3650)>continuing(3670) && continuing(3670)>continuing(4250));
    // A small fresh prior can recover after a contradictory observation.
    float odds=2*timing.repeatOdds(600);
    float onTime=timing.likelihood(0,30);
    assert(late<onTime && late+odds*.1f*continuing(3660)>onTime);
    assert(continuing(0)>0 && onTime>odds*continuing(0));
    // Two nearby points on one long leg share the same interpolation error.
    auto same=[&](bool shared){return timing.continuation(100,200,longLeg,700,200,longLeg,shared);};
    assert(same(true)>same(false));
    timing.change=1;assert(timing.repeatOdds(600)==0);
    timing.clock.disruption=0;assert(timing.likelihood(3660,30)==0);
}
static void boarding(){
    BoardingNoise n;
    float previous=n.exposure(0,5,0);
    std::array<float,3> mass{0,1,0};
    assert(previous>0 && previous<1 && n.refresh && n.wide && n.memoryS==600);
    auto frozen=n;frozen.memoryS=0;
    assert(!frozen.predict(mass,3,previous,60));
    assert(!n.predict(mass,3,previous,0) && !n.predict(mass,3,0,60));
    assert(!n.predict(mass,1,previous,60) && !n.predict(mass,4,previous,60));
    float distant=n.exposure(600*600,5,0),fast=n.exposure(0,5,12);
    assert(distant>0 && distant<previous && fast>0 && fast<distant);
    assert(n.exposure(0,100,0)<previous && n.exposure(600*600,100,0)>distant);
    field::MotionQuality uncertain{field::MotionQuality::encode(5),0};
    assert(n.exposure(0,5,12,uncertain)>fast && n.exposure(0,5,0,uncertain)<previous);
    // Doppler resolution controls where we represent the likelihood.
    // Even an imprecise speed favours plausible motion over a stand.
    PositionNoise receiver;
    auto broad=receiver.forMotion(uncertain);
    assert(receiver.resolvesMotion(4,1) && !receiver.resolvesMotion(4,.1f));
    assert(!broad.resolvesMotion(4,1) && broad.resolvesMotion(12,1));
    assert(!receiver.resolvesMotion(NAN,1) && !receiver.resolvesMotion(-4,1));
    float against=n.forward(-2,2,1),along=n.forward(2,2,1);
    assert(against==0 && along==1 && n.forward(0,0,1)==.5f && n.forward(0,1,1)==.5f);
    assert(receiver.resolvesMotion(12,.5f) && !receiver.resolvesMotion(12,against));
    field::MotionQuality wideBearing{0,field::MotionQuality::encode(90)};
    float confidence=receiver.motion.alignment(wideBearing);
    assert(n.forward(-2,2,confidence)>against && n.forward(2,2,confidence)<along);
    receiver.course.weight=n.courseWeight;
    auto exact=receiver.course.observe(1,0,12);
    auto uncertainCourse=receiver.forMotion(wideBearing).course.observe(1,0,12);
    assert(exact.ratio(-1,0,1)>0 && exact.ratio(-1,0,1)<uncertainCourse.ratio(-1,0,1));
    assert(uncertainCourse.ratio(-1,0,1)<1 && uncertainCourse.ratio(1,0,1)>1);
    assert(broad.speedLikelihood(4,{4,0})>broad.speedLikelihood(4,{}));
    // When the rider may still be waiting, an apparent slowdown has
    // less influence on future interruptions. A later run restores odds.
    Disruption line{.08f},wait=line,part=line;
    line.condition(1000,.9f,1,0);
    part.condition(1000,.9f,1,0,previous);
    wait.condition(1000,.9f,1,0,1);
    assert(wait.posterior==wait.base && wait.posterior<part.posterior && part.posterior<line.posterior);
    part.condition(31000,.01f,1,0,fast);
    assert(part.posterior>0 && part.posterior<part.base);
    // A weak chance to choose again moves the odds. A subsequent fix
    // can restore a branch that had rounded to zero in the display.
    auto odds=[&](float here,float elapsed){
        auto w=mass;assert(n.predict(w,3,here,elapsed));
        assert(w[0]==w[2] && fabsf(w[0]+w[1]+w[2]-1)<1e-6f);
        return logf(w[0])-logf(w[1]);
    };
    float weak=odds(fast,1),near=odds(previous,1);
    assert(-85<weak && weak<near && near<0 && near+12>0);
    assert(odds(previous,10)>near);
    n.memoryS*=6;assert(odds(previous,1)<near);
    // Split the same elapsed time with no extra likelihoods. Leave
    // scratch slots outside the live set untouched.
    auto split=mass;
    assert(n.predict(split,2,1,1) && n.predict(split,2,1,9) && n.predict(mass,2,1,10));
    assert(fabsf(mass[0]-split[0])<1e-6f && mass[2]==0 && split[2]==0);
}
static void alignment(){
    AlignmentNoise model;PositionNoise pos;
    auto first=[&](float scheduled,float nearby,float sigma,float power=1.f){
        AlignmentOdds o;o.observe(1000,scheduled,nearby,sigma,power,pos,model);return o;
    };
    assert(!first(30000,NAN,8).stamp); // no supported local railway
    assert(first(20000,8,10).probability()>first(20000,8,2500).probability());
    assert(first(20000,8,10).probability()>first(20000,8,10,.5f).probability());
    assert(first(20000,30,10).probability()<first(20000,8,10).probability());
    auto o=first(10,4,10);
    assert(o.probability()>0 && o.probability()<model.prior);
    o.observe(601000,18700,5,8,1,pos,model);
    assert(o.probability()>.99f && o.probability(false)>0);
    float after=o.logOdds;
    for(int t:{1000,601000})o.observe(t,0,20,5,1,pos,model);
    assert(o.logOdds==after);
    o.observe(1201000,5,6,8,1,pos,model);
    assert(o.probability()<.01f);
    model.power=0;assert(!first(20000,8,10).stamp);
}
static void mobility(){
    MobilityNoise m;
    assert(m.evidence(300,8,1.3f)<m.evidence(300,80,1.3f));
    assert(fabsf(m.evidence(300,500,-1))<.05f && m.evidence(300,500,-1)>m.evidence(300,80,-1));
    assert(m.evidence(0,8,1.4f)<m.evidence(0,8,0));
    assert(m.evidence(NAN,5,25)>0 && m.evidence(NAN,5,-1)==0);
    assert(m.reachable(60,500,5,0)<m.reachable(500,500,5,0));
    assert(m.reachable(60,500,5,0)<m.reachable(60,500,200,0));
    assert(m.reachable(60,500,5,0)<m.reachable(60,500,5,20));
    assert(m.reachable(60,500,5,0)>0 && m.reachable(60,NAN,5,0)==1);
    // A repeated, broad network observation after a gap must not put
    // a stationary rider hundreds of metres away on the railway.
    MobilityOdds remote,platform;
    remote.at=platform.at=0;remote.logRail=platform.logRail=logf(.09f/.91f);
    remote.previousM=500;platform.previousM=5;
    remote.previousSigma=platform.previousSigma=80;
    remote.observe(473,500,173,-1,m);platform.observe(473,500,173,-1,m);
    assert(remote.probability()<.4f && platform.probability()>.5f);
    auto delayed=remote;
    delayed.observe(12,2,7,20,m);
    assert(delayed.previousM==500 && delayed.at==473 && delayed.logRail>remote.logRail);
    for(int i=0;i<10;++i)remote.observe(474+i,5,6,25,m);
    assert(remote.probability()>.99f);
    MobilityOdds p;
    for(int i=0;i<100;++i)p.observe(i,420,7,1.3f,m);
    assert(p.probability()>0 && p.probability()<.01f);
    auto copy=p;
    p.observe(99,0,1,18,m);assert(p.logRail==copy.logRail);
    p.observe(89,0,8,13,m);assert(p.logRail>copy.logRail && p.at==99);
    for(int i=100;i<120;++i)p.observe(i,3,7,22,m);
    assert(p.probability()>.99f && p.probability(false)>0);
    p.observe(125,200,30,-1,m);
    auto still=p;
    p.observe(126,200,30,-1,m);still.observe(135,200,30,-1,m);
    assert(p.logRail>still.logRail);
    m.speedPower=m.positionPower=0;
    p.observe(10000,500,3,1.5f,m);assert(fabsf(p.probability()-m.railPrior)<1e-5);
}
static void course(){
    CourseNoise model;
    assert(model.observe(1,0,20).ratio(1,0,1)==1);
    model.weight=.5f;
    auto slow=model.observe(1,0,.2f),fast=model.observe(1,0,30);
    assert(fast.ratio(-2,0,2)>0 && fast.ratio(-2,0,2)<slow.ratio(-2,0,2));
    assert(fast.ratio(3,0,3)>slow.ratio(3,0,3) && slow.ratio(3,0,3)>1);
    assert(fast.ratio(0,0,0)==1 && fast.ratio(0,1,1)>fast.ratio(-1,0,1));
    for(auto invalid:{model.observe(1,0,0),model.observe(0,0,30),model.observe(1,0,NAN)})
        assert(invalid.ratio(1,0,1)==1);
    double sum=0;
    for(int i=0;i<720;++i)sum+=fast.ratio(cosf(i*.00872664626f),sinf(i*.00872664626f),1);
    assert(fabs(sum/720-1)<1e-5);
    float odds=1;
    for(int i=0;i<5;++i){
        float r=fast.ratio(1,0,1)/fast.ratio(-1,0,1);
        odds*=i<2?1/r:r;
        if(i==1)assert(odds>0 && odds<.1f);
    }
    assert(odds>1);
}
static void discovery(){
    DiscoveryNoise neutral,n;
    n.running=.9f;n.boardingOdds=8;
    assert(neutral.speed(2000,180,.2f,60,27,5)==1 && neutral.platform(1,0,10)==0);
    float slow=n.speed(2000,180,.2f,60,27,5);
    float fast=n.speed(36000,1440,.2f,300,27,5);
    assert(slow>0 && fast>slow && n.speed(2000,180,.2f,60,27,300)>slow);
    assert(n.speed(36000,1440,.2f,-60,27,5)<fast);
    assert(n.speed(36000,1440,.2f,-60,27,5)>0);
    float stand=n.platform(600,.5f,10);
    assert(stand>n.platform(600,2,10) && stand>n.platform(1200,.5f,10));
    assert(n.platform(3600,15,300)>0 && n.platform(-30,1,1)==0);
    assert(n.presence(120,60)>n.presence(-120,60));
    assert(n.presence(-120,300)>n.presence(-120,60));
    // A speed match can overcome earlier support for a different station.
    assert(fast>slow*(1+stand*n.presence(-300,60)));
}
static void partialCodes(){
    using namespace pixel;
    auto a=ecef(47,8,200),b=ecef(47.005,8,200);
    auto logOdds=[&](XYZ source,float sigma,float power){
        RangePanel panel;RangePanel::Reference ref;
        panel.noise.phasePower=power;
        for(unsigned i:{0,1}){
            RangeObservation r;
            r.xyz=i?XYZ{1.8e7,0,1.96e7}:XYZ{2.6e7,0,5.e6};
            auto ns=1000000000LL-llround(geometric(source,r.xyz)*1.e9/C);
            r.m={Code::NoTow|(ns%1000000),0,sigma,12,0,0,i+1};
            r.ura=RangeObservation::Broadcast;
            panel.add(r,ref);
            if(!i)assert(panel.cost(a)==0 && panel.cost(b)==0);
        }
        return panel.noise.weight(-1)*(panel.cost(b)-panel.cost(a));
    };
    double weak=logOdds(a,700,.5f),strong=logOdds(a,20,.5f);
    assert(weak>0 && strong>weak && logOdds(a,20,.25f)<strong);
    assert(logOdds(a,20,0)==0 && std::isfinite(strong));
    // A later burst favours the other position. Neither has zero mass.
    assert(weak+logOdds(b,20,.5f)<0);
}
int main(){
    partialCodes();motionAccuracy();
    course();mobility();discovery();disruption();rolling();rollingSearch();sharedPace();
    pixel::RangeNoise ranges;
    assert(!ranges.weight(-1,0) && ranges.weight(-1,1)>0);
    assert(ranges.weight(-1,400)<ranges.weight(-1,750) && ranges.weight(-1,750)<ranges.weight(-1,2000));
    assert(ranges.weight(1,500)<ranges.weight(20,500) && ranges.weight(20,500)<ranges.weight(20));
    recovery();weak();timing();product();tuning();receptionLearning();railIntegral();passages();alignment();boarding();
    puts("Soft evidence: phase recovery, accumulated odds, joint product and tuning passed.");
}
