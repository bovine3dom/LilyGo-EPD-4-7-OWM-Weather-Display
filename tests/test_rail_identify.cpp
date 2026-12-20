// SPDX-License-Identifier: GPL-3.0-only
// Focused device-matcher tests: real samples, required vs optional calls, and a dense interchange.
#include "../firmware/atlas_pro/src/train_picker.h"
#include "../tools/ridebook/rail_view.hpp"
#include <cassert>
#include <cstdio>
#include <set>
#include <vector>
using namespace ridebook;
constexpr uint32_t Date=20261210,Day=1796857200;
enum Pattern {Express,Local,Request,Approx,Passing,Reverse};
struct Run {Pattern pat;unsigned base=36000;};
struct Pack {
    std::vector<uint8_t> b{'R','D','T','1'};Timetable tt;
    void put(uint64_t v,int n){for(int j=0;j<n;++j)b.push_back(uint8_t(v>>(8*j)));}
    // A 280 s approach and a 30 s stop. The feed prints only departure.
    explicit Pack(const std::vector<Run>& runs,unsigned localTime=310,unsigned printedDwell=0,unsigned expressTime=500){
        put(0,4);put(Day,4);put(Day+86400,4);put(7,8);
        for(unsigned n:{1u,3u,unsigned(runs.size()),16u,8u})put(n,2);
        put(Day,4);put(Date,4);
        for(int i=0;i<3;++i){put(11+i,4);put(5000*i,4);put(5000*i,4);put(0,4);put(i*2,2);}
        unsigned starts[]={0,2,5,8,11,14};
        for(auto r:runs){put(1,4);put(r.base,4);put(starts[r.pat],2);put(6,2);put(r.pat==Express || r.pat==Reverse?2:3,1);}
        auto call=[&](unsigned k,unsigned flag,unsigned at,unsigned wait=0){put(k,1);put(flag,1);put(at,2);put(at+wait,2);};
        call(0,0,0);call(2,0,expressTime);for(unsigned f:{0,4,1,2}){call(0,0,0);call(1,f,localTime,printedDwell);call(2,0,500);}
        call(2,0,0);call(0,0,500);for(char c:{'A','\0','B','\0','C','\0','R','\0'})b.push_back(c);
        auto crc=record_crc(b.data()+8,b.size()-8);for(int i=0;i<4;++i)b[4+i]=uint8_t(crc>>(i*8));
        assert(tt.load(b.data(),b.size()));
    }
};
static uint32_t tick(int t){return uint32_t(1000*(t+1));}
static void fix(RideSession& s,const Timetable& tt,int t,int trouble=0){
    float x=4000+20*t;
    if(trouble==1 && t>=48 && t<=53)return; // tunnel over B
    bool bad=t==50;
    s.fix(tt,tick(t),trouble==2 && bad?0:Day+36200+t,trouble==3 && bad?7:72,x,x,0,trouble==4 && bad?100:6,
          trouble==5 && bad?-1:1,!(trouble==6 && bad));
}
static void arrivalImport(){
    for(unsigned length:{10u,30u,60u,90u}){
        Pack p({{Local}},310,length);
        auto q=p.tt.plan({0,Date});
        assert(q.arr(1)==q.publishedArr(1) && dwell(q,1)==int(length));
    }
    for(unsigned seconds:{0u,1u,59u,60u,90u,120u,250u}){
        // The shortest 5 km run with a stop at each end takes 139 whole seconds.
        Pack p({{Local},{Passing},{Request}},seconds);
        for(int run:{0,1,2}){
            auto q=p.tt.plan({run,Date});
            assert(q.arr(0)==q.dep(0) && q.arr(2)==q.dep(2));
            assert(q.dep(1)==Day+36000+seconds && q.publishedArr(1)==q.dep(1));
            assert(q.arr(1)>=q.dep(0) && q.dep(1)-q.arr(1)==(run?0:std::min({30,int(seconds/2),std::max(15,int(seconds)-139)})));
            assert(dwell(q,1)==q.dep(1)-q.arr(1));
        }
    }
}
static void witness(){
    Pack p({{Express},{Local},{Reverse}});auto& tt=p.tt;
    for(int trouble=0;trouble<=6;++trouble){
        RideSession s;for(int t=0;t<=100;++t){
            fix(s,tt,t,trouble);if(t<70 && (trouble!=5 || t!=50))assert(s.service.run<0);
        }
        auto l=s.choices(tt,tick(100));assert(!s.events.n && !s.meter.visit_count);
        if(!trouble){assert(l.total==1 && !l.includes && s.service.run==0 && !s.service.confirmed && !s.hasRange(tick(100)));
            assert(!s.useTrain(tt,{1,Date},tick(100)) && !s.useTrain(tt,{2,Date},tick(100)));}
        else{assert(!s.trail.passed && l.total==2 && s.service.run<0);}
    }
    // Reverse the travel direction. A single fix across a gap cannot witness the crossing.
    Trail west;for(int t=0;t<=100;++t)west.sample({Day+36200+unsigned(t),6000.f-20*t,-1},72,tt.anchors,tt.stations);
    assert(west.passed==(uint64_t(1)<<1) && west.moving());
    RideSession jumped;for(int t=0;t<=100;++t)fix(jumped,tt,t);
    assert(jumped.service.run==0 && jumped.trail.passed);
    jumped.fix(tt,tick(101),Day+37501,72,6020,6020,0,6,1);
    assert(!jumped.trail.passed && !jumped.trail.n && !jumped.events.n && jumped.reference().run<0);
    Pack optional({{Local},{Request},{Approx},{Passing},{Express}});RideSession s;
    for(int t=0;t<=100;++t)fix(s,optional.tt,t);
    auto l=s.choices(optional.tt,tick(100));assert(s.service.run<0 && l.total==4 && !s.service.estimateAt);
    for(unsigned i=0;i<l.n;++i)assert(l.items[i].key.run>0);
    auto depart=uint32_t(optional.tt.plan({0,Date}).dep(1));
    Evidence e;e.add({12,depart,true});auto at=optional.tt.match(e,{}, {depart+38,6000,1});
    assert(at.total==2 && at.items[0].key.run==0 && at.items[1].key.run==1);
    assert(s.split(tick(101),[](const RideMeter&){return true;}));assert(!s.trail.passed && !s.trail.n && !s.service.candidates);
}
static void dense(){
    std::vector<Run> runs(17,{Express});runs.push_back({Express,35100});Pack clones(runs);
    RideSession s;for(int t=0;t<=25;++t)fix(s,clones.tt,t);
    auto& tt=clones.tt;assert(s.service.candidates==18 && s.reference().run<0 && s.hasRange(tick(25)));
    assert(s.service.lowMinutes==0 && s.service.highMinutes==15); // Outlier is beyond the first 16.
    auto a=s.choices(tt,tick(25));assert(a.n==16 && a.total==18 && a.more() && !a.skipped);
    auto b=s.choices(tt,tick(25),a.items[15]);assert(b.n==2 && b.total==18 && b.skipped==16 && !b.more());
    assert(b.items[1].key.run==17 && s.useTrain(tt,b.items[1].key,tick(25)));
    assert(!s.hasRange(tick(25)) && s.progress(tt,tick(25)).seconds==896);
    assert(s.useTrain(tt,{},tick(25)) && s.hasRange(tick(25)));
    badge::TrainPicker pager;unsigned row=0;pager.update(tt,s,tick(25),row,true);
    row=pager.list.rows(false)-1;assert(!pager.select(tt,s,tick(25),row) && pager.list.skipped==16);
    row=pager.list.rows(false)-1;assert(!pager.select(tt,s,tick(25),row) && !pager.list.skipped);
    assert(s.useTrain(tt,{17,Date},tick(25)+4000) && s.useTrain(tt,{},tick(25)+4000));
    // All 17 identical passages agree. A differing estimate on any page forces a range.
    runs.resize(17);Pack equal(runs);s={};for(int t=0;t<=25;++t)fix(s,equal.tt,t);
    assert(s.service.candidates==17 && s.reference().run<0 && s.hasRange(tick(25)) && s.service.highMinutes==s.service.lowMinutes);
    s.pause(tick(25)+4000);assert(!s.hasRange(tick(25)+4000) && s.choices(equal.tt,tick(25)+4000).total==17);
    // Keep a finger on a local train while new fixes prove we passed its station. Release must never pin it.
    Pack two({{Express},{Local}});s={};for(int t=0;t<=25;++t)fix(s,two.tt,t);
    pager.update(two.tt,s,tick(25),row,true);row=1;
    while(row<=pager.list.n && pager.list.items[row-1].key.run!=1)++row;
    assert(row<=pager.list.n);for(int t=26;t<=72;++t)fix(s,two.tt,t);
    assert(!pager.select(two.tt,s,tick(72),row) && row==0 && s.selected.run<0 && pager.list.total==1);
}
static void historical(){
    Pack pack({{Express},{Local}},450,20);auto& tt=pack.tt;Trail t;
    auto express=tt.plan({0,Date}).profile(0);
    for(int seconds:{50,90,130,170,210})t.points[t.n++]={Day+36120+unsigned(seconds),express.at(seconds).metres,1};
    // At B, the local is on time. The express alone fits the earlier pace.
    Position latest{Day+36450,5000,1};auto one=tt.match({},{},latest);
    assert(one.total==2 && one.service.guess.run==1); // The latest fix on its own favours the local.
    auto full=tt.match({},t,latest);
    for(int k=0;k<2;++k){
        DelayState fit;fit.fit(tt.plan({k,Date}),{},t,latest);
        printf("History: %s delay %.1f s, log likelihood %+.3f, schedule overlap %.3f, score %d.\n",
               k?"local":"express",fit.seconds,fit.logEvidence,fit.integrate(),fit.score());
    }
    assert(full.total==2 && full.service.guess.run==0 && full.items[0].key.run==0);
    RideSession s;s.started=true;s.trail=t;s.position=s.compared=latest;s.lastAt=1000;s.lastUtc=latest.utc;s.service=full.service;
    assert(s.reference().run<0);s.pause(5000);
    for(unsigned ms:{120000u,300000u,7200000u}){
        auto list=s.choices(tt,1000+ms);assert(list.total==2 && list.service.guess.run==0);
        unsigned row=0;badge::TrainPicker picker;picker.update(tt,s,1000+ms,row,true);picker.focusSuggestion(s,row);
        assert(!picker.fresh && picker.available && row==1);row=2;
        assert(picker.select(tt,s,1000+ms,row) && s.selected.run==1);assert(s.useTrain(tt,{},1000+ms));
    }
    assert(s.split(7201000,[](const RideMeter&){return true;}) && !s.choices(tt,7202000).total);
    Trail longLog;for(int j=0;j<=5400;++j)longLog.sample({Day+36120+unsigned(j),float(j*23),1},83,tt.anchors,tt.stations);
    assert(longLog.n==Trail::Limit && longLog.points[0].utc<=Day+36125 && longLog.points[longLog.n-1].utc>Day+41460);
    assert(longLog.points[longLog.n-8].utc>Day+41000 && longLog.points[1].utc<longLog.points[12].utc);
    Pack tied({{Express},{Express}});assert(tied.tt.match({},t,latest).service.guess.run<0);
}
static void sharedStops(){
    auto before=[](const Timetable& tt){RideSession s;for(int t=0;t<=20;++t)fix(s,tt,t);return s;};
    Pack twins({{Local},{Local}});auto s=before(twins.tt);
    TunnelAnchor a{s.position,tick(20),0,0,20};s.pause(tick(28));
    auto at=[&](unsigned sec){return scheduleCoast(twins.tt,s,a,a.at+sec*1000);};
    assert(s.service.candidates==2 && s.reference().run<0 && s.coast.n==2);
    assert(at(44).ok && !at(44).platform);
    for(unsigned t:{45u,60u,89u}){auto f=at(t);assert(f.ok && f.platform && f.chain==5000 && f.speed==0 && f.atStation==12 && f.next<0);}
    assert(at(91).chain>5000 && !at(91).platform && s.meter.visit_count==0 && !s.events.n);
    Pack different({{Local},{Express}});s=before(different.tt);
    assert(!scheduleCoast(different.tt,s,a,a.at+45000).ok); // One calls at B; the other runs through.
    assert(s.useTrain(different.tt,{0,Date},a.at) && scheduleCoast(different.tt,s,a,a.at+45000).platform);
    assert(s.useTrain(different.tt,{1,Date},a.at) && !scheduleCoast(different.tt,s,a,a.at+45000).platform);
    Pack one({{Local}});s=before(one.tt);assert(s.service.run==0 && !s.service.confirmed);
    assert(scheduleCoast(one.tt,s,a,a.at+45000).platform); // Likely train before two observed platform stops.
    Pack crowded(std::vector<Run>(18,{Local}));s=before(crowded.tt);
    assert(s.service.candidates==18 && !s.coast.n && !scheduleCoast(crowded.tt,s,a,a.at+45000).ok);
    s=before(twins.tt);s.changeLine();assert(!at(45).ok && !s.coast.n);
}
static void departureEvidence(){
    Pack p({{Local},{Request},{Approx},{Passing},{Express},{Reverse}});
    auto plan=[&](int run){return p.tt.plan({run,Date});};
    auto q=plan(0);auto t=uint32_t(q.dep(1)-90);
    RideSession s;s.started=true;s.selected={0,Date};s.lastUtc=t;
    TunnelAnchor a{{t,5150,1},tick(20),0,0,20,6};
    auto infer=[&](const TunnelAnchor& x){return RailFusion{}.at(p.tt,s,x,x.at+20000);};
    auto single=infer(a);
    assert(single.departure.call==1 && single.departure.waiting>.9f && single.point.platform);
    assert(single.point.chain==a.fix.chain && single.positionSpread>50); // The moving path still contributes.
    auto motion=a;motion.paceFrom={t-15,5005,1};
    RailFusion bank;
    auto moving=bank.at(p.tt,s,motion,motion.at+20000);
    PositionDensity d;
    bank.describe(p.tt,s,motion,motion.at+20000,d);
    assert(d.n==2 && !d.partial && fabsf(d.total-1)<.00001f);
    assert(d.median()==moving.point.chain && d.paths[1].alternate && d.paths[1].platform);
    assert(fabsf(d.paths[1].mass-moving.departure.waiting)<.00001f);
    DepartureFactors factors;
    departureBelief(q,a.fix,a.mps,a.sigma,motion.paceFrom,0,&s.events,&factors);
    float odds=factors.timetable*factors.position*factors.motion*factors.visit;
    assert(fabsf(odds/(1+odds)-moving.departure.waiting)<.00001f);
    assert(bank.at(p.tt,s,motion,motion.at+20000).positionSpread==moving.positionSpread);
    auto stale=motion;++stale.at;PositionDensity empty;bank.describe(p.tt,s,stale,stale.at+20000,empty);
    assert(!empty.n && !empty.density(0));
    assert(moving.departure.waiting<.5f && !moving.point.platform && moving.point.chain>a.fix.chain);
    assert(!moving.speedKnown && moving.positionSpread>single.positionSpread);
    auto coarse=motion;coarse.sigma=60;
    assert(infer(coarse).point.platform);
    for(auto invalid:{Position{t-15,5005,-1},Position{t-121,5005,1},Position{t,5005,1},
                      Position{t-15,4900,1},Position{t-15,5005,1,12}}){
        auto x=a;x.paceFrom=invalid;assert(infer(x).departure.waiting==single.departure.waiting);
    }
    auto beyond=a;beyond.fix.chain+=750;
    assert(!infer(beyond).point.platform);
    auto due=a;due.fix.utc+=90;
    assert(infer(due).departure.call<0 && !infer(due).point.platform);
    for(int k:{1,2,3,4})assert(departureBelief(plan(k),a.fix,a.mps,a.sigma,{},0).call<0);
    auto usual=q;usual.typical=true;assert(!departureRule(usual,1).utc && !departureRule(q,2).utc);
    auto reverse=plan(5);TunnelAnchor b{{uint32_t(reverse.dep(0)-90),9850,-1},123,0,0,NAN,6};
    assert(forecast(reverse,b,20123).platform && forecast(reverse,b,100123).chain<b.fix.chain);
    // A real departure supersedes the prior, including when the service is only a guess.
    assert(s.events.add({12,t-1,true}));assert(scheduleCoast(p.tt,s,a,a.at+20000).speed>0);
    s.selected={};s.service.guess={0,Date};
    auto observed=infer(a);
    assert(observed.departure.waiting<.01f && observed.point.speed>0);
    assert(!s.meter.visit_count && s.events.n==1);
}
static void fusedMotion(){
    Pack p({{Local},{Express,36060}});RideSession s;for(int t=0;t<=20;++t)fix(s,p.tt,t);
    TunnelAnchor a{s.position,tick(20),0,0,100/3.6f};RailFusion bank;
    assert(s.service.candidates==2 && s.service.guess.run==0 && s.reference().run<0);
    uint32_t now=a.at+55000;auto local=bank.at(p.tt,s,a,now);
    assert(local.point.ok && local.point.platform && local.point.chain==5000 && local.point.speed==0);
    PositionDensity pair;bank.describe(p.tt,s,a,now,pair);
    assert(pair.n==2 && pair.paths[0].platform && !pair.paths[1].platform && local.point.chain==pair.median());
    assert(!local.speedKnown && local.speedSpread>0); // the competing express can be moving
    assert(s.useTrain(p.tt,{1,Date},now));auto express=bank.at(p.tt,s,a,now);
    assert(!express.point.platform && express.point.chain>5000 && express.point.speed>0);
    assert(s.useTrain(p.tt,{},now));assert(bank.at(p.tt,s,a,now).point.platform);
    assert(s.meter.visit_count==0 && !s.events.n);
    // Select during the outage, after the separate speed anchor and the fresh position were cleared.
    s.pause(a.at+7000);assert(!s.position.utc && s.compared.utc);
    assert(s.useTrain(p.tt,{0,Date},now));auto restored=measuredAnchor(p.tt,s,{},now);
    auto replayed=bank.at(p.tt,s,{},now);
    assert(restored.fix.utc==s.compared.utc && !std::isfinite(restored.mps) && replayed.point.platform);
    assert(s.meter.visit_count==0 && !s.events.n);
    DelayState lag;lag.observation(10000,3600,12);lag.observation(10045,3597,80);
    assert(fabsf(lag.seconds-3600)<1 && lag.variance>0);
    float unchanged=lag.seconds;lag.observation(10045,0,1);assert(lag.seconds==unchanged);
    Pack many(std::vector<Run>(18,{Local}));s={};for(int t=0;t<=20;++t)fix(s,many.tt,t);
    assert(!s.coast.n);s.service.guess={0,Date};auto uncertain=RailFusion{}.at(many.tt,s,a,now);
    assert(uncertain.point.platform && !uncertain.speedKnown);
    // At 180 km/h average the running-time residual grows from a real speed observation.
    // The delay of the service is a different variable.
    Pack fast({{Express}});fast.tt.anchors[2].chain=25000;RideSession expressRide;expressRide.started=true;expressRide.selected={0,Date};
    TunnelAnchor entry{{Day+36040,2000,1,0},123,0,0,50};RailFusion expressBank;
    auto cruising=expressBank.at(fast.tt,expressRide,entry,120123);
    assert(fabsf(cruising.point.speed-62.81f)<.01f && cruising.speedSpread>6 && cruising.positionSpread>650 && cruising.positionSpread<800 && cruising.speedKnown);
    // A possible interruption on the selected express must change
    // distance AND speed on the same cells. A no-delay rank still runs.
    RailFusion incident;
    Disruption d{.08f};d.episodes=serviceCycle;incident.disruption(d);
    auto law=incident.query(fast.tt,expressRide,entry,180123);
    auto regular=expressBank.query(fast.tt,expressRide,entry,180123);
    assert(law.valid() && regular.valid() && law.density->n==1);
    auto& p0=law.density->paths[0];auto& normal=regular.density->paths[0];
    assert(p0.x[1]<normal.x[1] && p0.x[MotionLaw::Half]==normal.x[MotionLaw::Half]);
    auto speeds=incident.velocities();assert(speeds && !speeds->interruption && speeds->slowTail==d.base);
    assert(speeds->moment(0,0).mean==0 && speeds->moment(0,MotionLaw::Half).mean>0);
    assert(!expressRide.meter.visit_count && !expressRide.events.n);
    auto end=expressBank.at(fast.tt,expressRide,entry,800123);
    assert(end.point.platform && end.pastEnd && !end.speedKnown && end.positionSpread==0 && !innovation(end,25000,6,1,0).ok);
}
static void riderLock(){
    Pack p({{Local},{Express}});RideSession s;auto& tt=p.tt;
    for(int t=0;t<=20;++t)fix(s,tt,t);
    RunKey local{0,Date},express{1,Date};
    assert(s.choices(tt,tick(20)).total==2 && s.useTrain(tt,local,tick(20)));
    auto check=[&](uint32_t now){
        auto list=s.choices(tt,now,{},express);
        assert(sameRun(s.reference(),local) && sameRun(s.suggestion(),local));
        assert(s.service.candidates==1 && s.coast.n==1 && sameRun(s.coast.keys[0],local));
        assert(list.total==1 && list.n==1 && sameRun(list.items[0].key,local) && !list.includes);
        assert(s.ranked(local,17000)==0 && s.ranked(express,0)==INT32_MAX);
    };
    check(tick(20));
    // The automatic matcher would exclude this train after a missed stop.
    for(int t=21;t<=100;++t)fix(s,tt,t);
    assert(s.trail.passed);
    check(tick(100));s.pause(tick(101));s.wake(tick(110),9000);check(tick(110));
    auto previous=s;
    assert(s.useTrain(tt,{},tick(110)) && s.selected.run<0 && sameRun(s.displayTrain(),express));
    // A receiver clock reset and an epoch outside the pack can invalidate
    // timing, but only the rider can revoke an identification.
    s=previous;
    for(auto utc:{Day+57000,Day+90000}){
        s.fix(tt,tick(111)+utc,utc,72,6100,6100,0,6,1);check(tick(111)+utc);
    }
    assert(s.split(tick(112)+Day+90000,[](const RideMeter&){return true;}));
    assert(s.selected.run<0 && !s.service.candidates);
}
static void timetablePrior(){
    using P=SchedulePrior;
    assert(P::density(-300)==0 && P::density(3600)==0 && P::density(0)==1);
    assert(P::density(-150)==.5f && P::density(1800)>0 && P::density(1800)<.1f);
    assert(P::density(-400)==0 && P::density(7200)==0);
    assert(P::overlap(-150,30)==.5f && fabsf(P::overlap(1800,90)-P::density(1800))<1e-6f);
    assert(P::overlap(-310,40)>0 && P::overlap(0,40)<1);
    double early=0,lateArea=0;
    for(int t=-300;t<3600;++t)(t<0?early:lateArea)+=P::density(t+.5f);
    assert(fabs(early-lateArea)<.01 && P::cdf(0)==.5f && P::quantile(.5f)==0);
    for(int i=0;i<=1000;++i)assert(fabsf(P::cdf(P::quantile(i*.001f))-i*.001f)<.00001f);
    // The odds include the schedule once. Repeating consistent samples
    // sharpens the clock likelihood without exponentiating the prior.
    DelayState late,onTime,wrong;
    for(unsigned i=0;i<20;++i){
        auto t=Day+60*i;
        late.observation(t,1800,30);onTime.observation(t,0,30);
        float odds=expf((onTime.score()-late.score())/600.f);
        float expected=P::density(1800);
        assert(odds>=.99f*expected && odds<1.2f*expected);
        int score=late.score();late.observation(t,0,3);assert(late.score()==score);
    }
    wrong.observation(Day,0,30);wrong.observation(Day+60,250,30);
    int once=wrong.score();wrong.observation(Day+120,-200,30);
    assert(once>0 && wrong.score()>once);
    Pack platform({{Local,36000},{Express,36000}});
    auto q=platform.tt.plan({0,Date});
    Position past{uint32_t(q.dep(1)-20),5600,1,0,5,20};
    auto phase=departureBelief(q,past,past.mps,past.spread,{},0);
    assert(phase.waiting<.01f && phase.evidence<.002f);
    auto alternatives=platform.tt.match({},{},past);
    assert(alternatives.n==2 && alternatives.items[0].key.run==1 &&
           alternatives.items[1].rank-alternatives.items[0].rank>3500);
    Pack p({{Express,34200},{Express,36150},{Express,36000}});
    auto list=p.tt.match({},{},{Day+36250,5000,1});
    assert(list.total==3 && list.items[0].key.run==2 && list.items[1].key.run==1);
    for(auto& row:list.items)if(row.key.run>=0){
        DelayState fit;fit.fit(p.tt.plan(row.key),{},{},{Day+36250,5000,1});
        DelayProfile profile;float mass=fit.integrate(&profile);
        assert(fabsf(logf(mass)+row.rank/600.f)<.001f && profile.scale>0);
        for(int j=1;j<=MotionLaw::Cells;++j)assert(profile.lag[j]<=profile.lag[j-1]);
    }
}
static void clockProjection(){
    // A long leg leaves room for both tails. Read the actual projected
    // map distribution, including the late side of the rider's train.
    Pack p({{Express}},310,0,11000);p.tt.anchors[2].chain=220000;
    RunKey key{0,Date};auto q=p.tt.plan(key);RailFusion bank;
    StationHint h;h.key=key;h.end=1;h.at=1000;h.utcMs=(q.dep(0)+5200)*1000;
    RideSession s;s.pin(key,h);
    for(unsigned now:{1000u,31000u,601000u}){
        auto f=bank.at(p.tt,s,{},now);
        PositionDensity d;bank.describe(p.tt,s,{},now,d);
        assert(f.point.ok && d.n==1 && f.point.chain==d.median());
        auto m=d.median();float back=m-d.paths[0].low,ahead=d.paths[0].high-m;
        assert(back>10*ahead && ahead>5000 && fabsf(d.below(m)-.5f)<.0001f);
        printf("Unobserved mid-leg: %.0f m behind, %.0f m ahead, %.3f behind median.\n",back,ahead,d.below(m));
    }
    // One static measurement during a published dwell. The service
    // identity is certain, but the eventual departure can be late.
    Pack stop({{Local}});auto plan=stop.tt.plan(key);
    s={};s.started=true;s.pin(key);bank.reset();
    TunnelAnchor a{{uint32_t(plan.dep(1)-2),5000,1,0,6,0},123,0,0,0,6};
    for(unsigned ms:{0u,1000u,11000u}){
        auto f=bank.at(stop.tt,s,a,a.at+ms);PositionDensity d;bank.describe(stop.tt,s,a,a.at+ms,d);
        assert(f.point.ok && d.n==1 && f.point.chain==d.median());
        if(ms<2000)assert(d.paths[0].low==5000 && d.paths[0].high==5000);
        else assert(d.below(5000,true)>0 && d.below(5000,true)<.5f);
    }
}
static void visibility(const RailPortals& map){
    // Identical track, two schedules. The local is still at the platform
    // while some express trajectories are deep inside the mapped bore.
    Pack p({{Local},{Express,36060}});
    float previous=1;
    for(int seen=0;seen<=8;++seen){
        RideSession s;for(int t=0;t<=20;++t)fix(s,p.tt,t);
        TunnelAnchor a{s.position,tick(20),0,0,20,7};
        uint32_t now=a.at+80000;RailFusion bank;RailRadio rf;
        for(int t=10;t>=0;t-=5)rf.sample(now-1000*t,0,3,14,seen,seen/2,0);
        auto initial=bank.at(p.tt,s,a,now);
        auto probability=[&](){
            auto d=bank.current(p.tt,s,a,now);assert(d && d->n>=2);
            return d->probability(5750,6250);
        };
        auto prior=probability();assert(prior>0 && prior<1);
        int rank=s.ranked({1,Date},0);
        bank.condition(p.tt,s,a,now,rf,map);
        assert(!bank.current(p.tt,s,a,now));
        auto final=bank.at(p.tt,s,a,now);
        auto posterior=probability();
        int after=s.ranked({1,Date},0);
        assert(posterior>0 && posterior<previous);
        previous=posterior;
        assert(rf.latest().contrast<0?(posterior<prior && after>rank):(posterior>prior && after<rank));
        assert(initial.point.ok && final.point.ok && final.reports==3 && !s.events.n);
        auto rev=s.revision;
        bank.condition(p.tt,s,a,now,rf,map);
        assert(rev==s.revision && probability()==posterior);
        RailView view;assert(!view.freeze(bank,p.tt,s,a,now,rf,map,false));
        auto list=s.choices(p.tt,now);
        float mass[2]{};auto d=bank.current(p.tt,s,a,now);
        for(unsigned j=0;j<d->n;++j)mass[d->paths[j].key.run]+=d->paths[j].mass;
        assert(fabsf(logf(mass[list.items[0].key.run]/mass[list.items[1].key.run])-
                    (list.items[1].rank-list.items[0].rank)/600.f)<.00001f);
        printf("P(deep in bore) %.3f -> %.3f with %d signals; express score %+d.\n",prior,posterior,seen,after-rank);
    }
    // A directional contrast applies to the actual position cells in both
    // directions. Advancing the display clock during the scan is harmless.
    Pack express({{Express},{Reverse}});
    for(int dir:{-1,1}){
        RideSession s;s.started=true;s.pin({dir>0?0:1,Date});
        TunnelAnchor a{{Day+36100,dir>0?2000.f:8000.f,dir},UINT32_MAX-4000,0,0,20,12};
        uint32_t now=a.at+185000;RailFusion bank;RailRadio rf;
        for(int t=10;t>=0;t-=5)rf.sample(now-1000*t,0,1,6,1,1,0);
        auto& tt=express.tt;
        bank.condition(tt,s,a,now,rf,map);
        auto initial=bank.at(tt,s,a,now);
        RailView view;assert(view.freeze(bank,tt,s,a,now,rf,map,true) && view.count>1);
        assert(!view.apply(tt,s,a,now,rf));
        float low=1e6f,high=0;
        for(unsigned j=0;j<view.count;++j){low=std::min(low,view.chain[j]);high=std::max(high,view.chain[j]);}
        for(unsigned j=0;j<view.count;++j)view.vote[j]=view.chain[j]>.5f*(low+high)?1:-1;
        bank.at(tt,s,a,now+1500);
        auto newer=a;newer.fix.utc++;newer.at++;
        auto stale=rf;stale.interrupt();
        assert(!view.apply(tt,s,a,now,stale) && !view.apply(tt,s,a,now+4501,rf));
        assert(!view.apply(tt,s,newer,now+1500,rf));
        assert(view.apply(tt,s,a,now+1500,rf));
        auto changed=bank.at(tt,s,a,now);auto d=bank.current(tt,s,a,now);
        assert(changed.views==1 && changed.reports==3 && d && d->n==1 && d->median()==changed.point.chain);
        assert(changed.point.chain>initial.point.chain && !view.freeze(bank,tt,s,a,now,rf,map,true));
        assert(s.joint.views.panels==1 && s.joint.find(s.selected)->views==1);
        bank.condition(tt,s,a,now+2000,rf,map);
        assert(bank.at(tt,s,a,now).point.chain==changed.point.chain);
    }
}
static void jointPosition(){
    // Same physical observation, two dated trains. Only the local has a
    // platform call before the next bore. Neither service is identified yet.
    Pack p({{Local},{Express,36060}});
    RideSession s;for(int t=0;t<=20;++t)fix(s,p.tt,t);
    assert(s.coast.n==2 && s.displayTrain().run==0);
    RunKey express{1,Date};
    // Even when every observation is followed by a fresh grid, fractions
    // of a rank unit survive the fix and periodic timetable search.
    auto repeated=s;PhaseLikelihood weak;
    for(auto& row:weak.phase)for(auto& x:row)x=1.0005f;
    for(int t=21;t<=40;++t){
        repeated.joint.get(express,0)->condition(weak);
        fix(repeated,p.tt,t);
    }
    auto i=repeated.coast.index(express);assert(i>=0 && !repeated.joint.n);
    assert(repeated.ranked(express,0)==repeated.coast.rank[i]-6);
    auto raw=s.coast;auto last=s.compared;auto events=s.events.n;
    TunnelAnchor a{s.position,tick(20),0,0,20,7};
    std::vector<uint8_t> b{'R','F','0','1',0,0,0,0,1,0,0,0,2,0,0,0,1,0,0,0,3,0};
    for(float end:{5600.f,6400.f,10000.f}){
        auto v=reinterpret_cast<uint8_t*>(&end);b.insert(b.end(),v,v+4);
        b.push_back(end==6400?RailPortals::Bore:RailPortals::Open);
    }
    auto crc=record_crc(b.data()+8,b.size()-8);memcpy(b.data()+4,&crc,4);
    RailPortals map;assert(map.open(b.data(),b.size(),1,2,1));
    visibility(map);
    RailRadio rf;RailFusion bank;
    auto feed=[&](int seconds,bool low){
        auto now=a.at+1000*seconds;
        if(rf.sample(now,0,3,15,low?0:6,low?0:3,0))bank.condition(p.tt,s,a,now,rf,map);
        return now;
    };
    for(int t=0;t<110;t+=5)feed(t,t>=65 && t<105);
    // Each distinct summary contributes once. The next fix carries
    // the marginal score and starts a fresh position distribution.
    auto resumed=s;uint32_t backAt=a.at+106000;
    float completed=resumed.joint.find(express)->logGain();
    assert(completed>0 && resumed.joint.find(express)->observed);
    resumed.fix(p.tt,backAt,a.fix.utc+106,72,6500,6500,0,6,1);
    assert(!resumed.joint.n && resumed.coast.logGain(express)==completed);
    auto now=feed(110,false);
    assert(s.joint.find(express)->reports==22 && s.displayTrain().run==1);
    auto ranked=s.choices(p.tt,now);
    assert(ranked.n==2 && ranked.items[0].key.run==1 && ranked.service.guess.run==1);
    auto fused=bank.at(p.tt,s,a,now);
    PositionDensity d;bank.describe(p.tt,s,a,now,d);
    assert(fused.reports && d.n>=2 && d.paths[0].key.run==1 && d.median()==fused.point.chain);
    // Sum over positions and phases to recover exactly the picker odds.
    float weights[2]{};
    for(unsigned i=0;i<d.n;++i)weights[d.paths[i].key.run]+=d.paths[i].mass;
    assert(fabsf(logf(weights[1]/weights[0])-(ranked.items[1].rank-ranked.items[0].rank)/600.f)<.00001f);
    assert(s.reference().run<0 && s.useTrain(p.tt,express,now));
    auto pin=bank.at(p.tt,s,a,now);
    PositionDensity only;bank.describe(p.tt,s,a,now,only);
    assert(only.total==1 && only.n==1 && sameRun(only.paths[0].key,express));
    assert(s.joint.n==1 && s.service.candidates==1 && s.choices(p.tt,now).total==1);
    for(int j=0;j<=MotionLaw::Cells;++j){
        assert(only.paths[0].x[j]==d.paths[0].x[j]);
        assert(only.paths[0].law.at(j)==d.paths[0].law.at(j));
    }
    // Pinning conditions on one service; its median can differ from the mixture.
    assert(pin.point.chain==d.paths[0].chain && pin.point.delay==fused.point.delay);
    for(int i=0;i<20;++i){
        bank.condition(p.tt,s,a,now,rf,map);
        auto unchanged=bank.at(p.tt,s,a,now);
        assert(unchanged.point.chain==pin.point.chain && unchanged.positionSpread==pin.positionSpread);
    }
    assert(s.useTrain(p.tt,{},now));
    bank.condition(p.tt,s,a,now,rf,map);
    assert(s.displayTrain().run==1 && s.reference().run<0 && s.choices(p.tt,now).total==2);
    assert(s.compared.utc==a.fix.utc && s.compared.utc>=last.utc && raw.n==s.coast.n);
    assert(s.events.n==events && s.meter.visit_count==0 && !s.meter.visit_ms);
    // A real fix supersedes the correction, and a new line drops all old distances.
    auto next=a;next.at=now+1000;next.fix.utc+=116;next.fix.chain=6800;
    auto back=bank.at(p.tt,s,next,next.at);
    assert(back.point.chain==next.fix.chain && !back.reports);
    float gain=s.joint.find(express)->logGain();assert(gain>0);
    s.fix(p.tt,next.at,next.fix.utc,72,6800,6800,0,6,1);
    assert(!s.joint.n && s.coast.logGain(express)==gain);
    bank.condition(p.tt,s,next,next.at,rf,map);
    assert(s.coast.logGain(express)==gain && !s.joint.n);
    s.changeLine();assert(!s.joint.n && !s.coast.logGain(express) && s.displayTrain().run<0);
}
static void kinematics(){
    // Cross covariance matters. The transition composes across a split
    // interval and stays positive semidefinite even for subsecond steps.
    RailCovariance fix{225,4,.64f};
    for(float t:{.01f,.2f,1.f,10.f,45.f,120.f}){
        auto one=fix.after(t,3),two=fix.after(.3f*t,3).after(.7f*t,3);
        assert(fabsf(one.xx-two.xx)<.0001f*one.xx && fabsf(one.xv-two.xv)<.001f);
        assert(fabsf(one.vv-two.vv)<.00001f && one.xv*one.xv<=one.xx*one.vv);
        assert(one.xx>RailCovariance({225,0,.64f}).after(t,3).xx);
    }
    Pack p({{Express},{Reverse}});
    for(int dir:{1,-1}){
        RideSession s;s.started=true;s.selected={dir>0?0:1,Date};
        // A constant-speed stretch after the departure ramp.
        auto leg=p.tt.plan(s.selected).profile(0);
        float speed=leg.goal;
        TunnelAnchor a{{Day+36000+uint32_t(lroundf(leg.timeTo(2000))),dir>0?2000.f:8000.f,dir},UINT32_MAX-4000,0,0,speed,15};
        a.speedVar=fix.vv;a.cross=fix.xv;
        auto tight=a;tight.sigma=6;
        RailFusion bank;
        assert(bank.at(p.tt,s,tight,tight.at).precise() && bank.at(p.tt,s,tight,tight.at+5000).precise());
        assert(!bank.at(p.tt,s,tight,tight.at+40000).precise());
        bank.reset();
        for(int dt:{0,1,5,10,20,40,120}){
            uint32_t now=a.at+1000*dt;
            auto e=bank.at(p.tt,s,a,now);
            PositionDensity d;bank.describe(p.tt,s,a,now,d);
            assert(e.point.ok && d.n==1 && e.point.chain==d.median());
            assert(e.nearby==d.nearby(e.point.chain));
            if(dt>=20)assert(!e.precise());
            assert(fabsf(e.point.chain-a.fix.chain-dir*speed*dt)<.01f);
            auto v=fix.after(dt,.18f*speed);
            // The first moments match continuous propagation until the
            // measured-speed envelope trims the fastest and slowest tails.
            float sigma=sqrtf(v.xx);
            if(dt<=10)assert(fabsf(e.positionSpread-sigma)<.1f && e.positionSpread<24);
            else assert(e.positionSpread<=sigma && e.positionSpread>.95f*sigma);
            auto bounds=a.reachable(now,dir,false);
            assert(d.paths[0].low>=bounds.low && d.paths[0].high<=bounds.high);
            assert(dir>0?d.paths[0].low>=a.fix.chain-60:d.paths[0].high<=a.fix.chain+60);
            assert(d.probability(-1,10001)==1);
            if(dir>0)std::printf("Motion t+%d: %.1f m, %.2f m/s; delay spread %.1f s.\n",dt,e.positionSpread,e.speedSpread,e.clockSpread);
        }
    }
}
static void railDensity(){
    PositionDensity d;
    d.add({},1000,25,.5f,true);d.add({},2000,50,.5f,false);
    assert(fabsf(d.density(1000)-2*d.density(2000))<.00001f && d.density(1500)==0);
    float integral=0;for(int s=0;s<3000;++s)integral+=d.density(float(s));
    assert(fabsf(integral-1)<.001f);
    // A stopped train is an atom, including on an exact pixel boundary.
    PositionDensity atom;atom.add({},1000,0,.6f,true);atom.add({},2000,15,.4f,false);
    assert(atom.median()==1000 && atom.probability(900,1000)==0 && atom.probability(1000,1001)==.6f);
    assert(atom.below(1000)==0 && atom.below(1000,true)==.6f && atom.below(1500)==.6f);
    // Many individually small alternatives can place the median far from
    // the highest peak, even with no mass between the peaks.
    PositionDensity mix;mix.add({},100,0,.35f,true);
    for(int j=0;j<30;++j)mix.add({},1000+j,0,.022f,false);
    assert(mix.median()>=1000 && mix.median()<1030 && !mix.probability(101,1000));
    PositionDensity overlap;overlap.add({},100,50,.5f,false);overlap.add({},150,50,.5f,false);
    assert(overlap.density(125)>overlap.density(100) && overlap.density(125)>overlap.density(150));
}
int main(){arrivalImport();kinematics();riderLock();jointPosition();timetablePrior();clockProjection();railDensity();departureEvidence();fusedMotion();sharedStops();historical();witness();dense();std::puts("Pass evidence, 6 interrupted crossings, request stops, all-candidate delay bounds, pagination and stale selection passed.");}
