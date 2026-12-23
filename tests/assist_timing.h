// SPDX-License-Identifier: GPL-3.0-only
// Included after the SD binding and rail_range_replay.h in test_europe_badge.cpp.
// A trial has a known train, one initial observation, and at most one radio
// window. The station clock and every candidate start are frozen at the seed.
#include <iomanip>
#include "../firmware/atlas_pro/src/assist_window.h"
namespace assist_timing {
using Time=int64_t;
struct Fix {
    Time utc,delivered;
    int lat,lon;
    float radius,speed,bearing;
    bool local=false;
    field::MotionQuality uncertainty{};
    sd::ReceiverEpoch epoch()const{
        float a=bearing*.01745329252f;
        sd::ReceiverEpoch e{int32_t(lround(lat*.01)),int32_t(lround(lon*.01)),utc/1000,uint32_t(utc),
            speed>=0?speed*3.6f:NAN,local?radius:ridebook::PositionNoise::android(radius),!local,uint16_t(utc%1000),false,
            bearing>=0?sinf(a):0,bearing>=0?cosf(a):0};
        e.uncertainty=uncertainty;return e;
    }
};
struct Target {Time utc;field::V xy;float sigma;bool badge;float speed=-1;};
struct Turn {
    Time start,end,ready;
    ridebook::TurnObservation measurement;
    float rolling=0;
};
struct Activity {
    Time start,end,ready;
    ridebook::CarriageSample sample;
};
struct Data {
    std::vector<Activity> motion;
    std::vector<Fix> phone,local;
    std::vector<Turn> turns;
    std::vector<Target> targets;
    void read(bool activity=false,bool rolling=false){
        char kind;
        while(std::cin>>kind){
            if(kind=='D'){
                assert(activity);
                Activity a{};auto& m=a.sample;auto& s=m.span;
                assert(std::cin>>a.start>>a.end>>a.ready>>s.rightDeg>>s.tiltDeg>>s.accelRms>>s.gapS
                       >>m.vibration>>m.horizontal);
                assert(a.start<a.end && a.end<=a.ready && (motion.empty() || a.start>=motion.back().end));
                s.start=uint32_t(a.start);s.end=uint32_t(a.end);
                if(s.accelRms<0)s.accelRms=NAN;
                if(m.vibration<0)m.vibration=NAN;
                if(m.horizontal<0)m.horizontal=NAN;
                if(!motion.empty())a.ready=std::max(a.ready,motion.back().ready);
                motion.push_back(a);
            }else if(kind=='M' || kind=='K' || kind=='R'){
                assert((kind=='R')==rolling);
                Turn t{};auto& m=t.measurement;
                assert(std::cin>>t.start>>t.end>>t.ready>>m.rightDeg>>m.tiltDeg>>m.accelRms>>m.gapS);
                if(kind=='K')assert(std::cin>>m.extraSigmaDeg);
                if(kind=='R')assert((std::cin>>t.rolling) && fabsf(t.rolling)<=1);
                assert(t.start<t.end && t.end<=t.ready);
                if(m.accelRms<0)m.accelRms=NAN;
                m.start=uint32_t(t.start);m.end=uint32_t(t.end);
                turns.push_back(t);
            }else if(kind=='L'){
                Fix f{};field::V xy;
                assert(std::cin>>f.utc>>xy.x>>xy.y>>f.radius>>f.speed>>f.bearing);
                f.delivered=f.utc;f.local=true;
                f.lat=lround(RailChart::latitude(xy)*1e7);f.lon=lround(RailChart::longitude(xy)*1e7);
                local.push_back(f);
            }else if(kind=='B'){
                Target t{};assert(std::cin>>t.utc>>t.xy.x>>t.xy.y>>t.sigma);t.badge=true;targets.push_back(t);
            }else{
                Fix f;assert((kind=='P' || kind=='Q') && (std::cin>>f.utc>>f.delivered>>f.lat>>f.lon>>f.radius>>f.speed>>f.bearing));
                if(kind=='Q'){
                    float speed,bearing;assert(std::cin>>speed>>bearing);
                    f.uncertainty={field::MotionQuality::encode(speed),field::MotionQuality::encode(bearing)};
                }
                // Split before scheduling. No reference can seed a trial, set
                // a deadline or satisfy a request in any arm.
                if(f.utc%15000<1000)targets.push_back({f.utc,book.project(f.lon*1.e-7,f.lat*1.e-7),f.radius/1.5096f,false,f.speed});
                else phone.push_back(f);
            }
        }
        assert(std::cin.eof());
        auto byTime=[](auto& a,auto& b){return a.utc<b.utc;};
        std::sort(phone.begin(),phone.end(),byTime);std::sort(targets.begin(),targets.end(),byTime);
        std::sort(local.begin(),local.end(),byTime);
        std::stable_sort(turns.begin(),turns.end(),[](auto& a,auto& b){return a.start<b.start;});
        // Process a delayed callback before any later interval, as on one writer thread.
        for(size_t i=1;i<turns.size();++i)turns[i].ready=std::max(turns[i].ready,turns[i-1].ready);
    }
    auto lower(Time t)const{return std::lower_bound(phone.begin(),phone.end(),t,[](auto& f,Time u){return f.utc<u;});}
    const Fix* recent(Time t)const{
        auto end=lower(t+1);
        while(end!=phone.begin()){
            auto& f=*--end;if(f.utc<t-60000)break;
            if(f.delivered<=t)return &f;
        }
        return nullptr;
    }
    const Fix* search(Time start,int warmup)const{
        const Fix* best=nullptr;
        for(auto it=lower(start+warmup);it!=phone.end() && it->utc<start+15000;++it){
            if(it->delivered>=start+15000)continue;
            if(!best || it->radius<=best->radius)best=&*it;
            if(best->radius<=25)break;
        }
        return best;
    }
};
struct Leg {
    Time begin,until;
    int source;unsigned run,day;
    std::string label;
    CardTrain train;
    bool identify(const Data& d){
        if(source>=0){
            sd::Hit h{};h.key={run,int32_t(day)};
            return lookup.begin(atlas.rideFiles()) && lookup.board(source,h,train);
        }
        Time next=begin;
        for(auto it=d.lower(begin);it!=d.phone.end() && it->utc<until;++it){
            auto f=it->epoch();
            if(it->utc<next || !MovingSearch::directed(f))continue;
            if(range_replay::service(f,label.c_str(),train)){begin=it->delivered;return true;}
            next=it->utc+30000;
        }
        return false;
    }
};
struct Trial {
    const Fix* seed=nullptr;
    Time decision=0,arrive=0,depart=0;
    field::V site{};
    unsigned seq=0;
    CardTrain train;
    // Set the incoming leg, as for a selected service on the card. Only the
    // previous public call and the run identity are assumed known here.
    bool init(const Leg& leg,unsigned previous,unsigned call,const Data& d,bool live){
        auto files=atlas.rideFiles();sd::Hit h=leg.train.match.at;h.seq=previous;
        if(!lookup.begin(files) || !lookup.board(leg.train.source,h,train))return false;
        StopName stop;ridebook::DatedCall plan;uint32_t id;
        if(!lookup.readCall(train,call-previous,stop,plan,id) || !stop.mapped())return false;
        seq=call;site=RailChart::point(stop.lon,stop.lat);
        // Try once a minute, starting eight minutes before the public call.
        // The live variant keeps looking during delays. Freeze the first
        // supported forecast; later observations cannot revise the trial.
        Time last=live?leg.until:std::min(leg.until,Time(plan.arrival-179)*1000);
        for(decision=Time(plan.arrival-480)*1000;decision<last;decision+=60000){
            if(decision<leg.begin)continue;
            seed=d.recent(decision);if(!seed || seed->utc<leg.begin)continue;
            static CardPassage path;static ProjectedCalls clock;
            path.clear();path.prepare(files,lookup,train,true);
            if(!path.ready())return false;
            path.observe(seed->epoch());clock.update(path,uint32_t(decision));
            auto p=clock.at(call);arrive=1000*Time(p.arrival);depart=std::max(arrive,1000*Time(p.departure));
            if(arrive>=decision+150000 && (!live || arrive<=decision+480000) && arrive<leg.until)return true;
        }
        return false;
    }
};
static void settle(uint32_t when){
    for(int k=0;k<256;++k){
        binding::cardWork(when,true);assert(!binding::cardRide->error);
        auto& j=*binding::cardRide;
        if(!j.hasWork() && !j.motionPending() && !(binding::cardNet && binding::europeanTrack() && binding::cardNet->due(when)) &&
           !(binding::cardNet && !j.manual && !j.connection.active && !binding::timedPath() &&
             (binding::hasFix || j.providers.available()) && j.ranges.graphPending(*binding::cardNet)))return;
    }
    assert(false);
}
// Change only the input receiver law. Scoring uses the original, independent
// reference uncertainty. Keep search times and selected reports identical.
struct NoiseTrial {
    float floor=0,scale=1,mapM=0,memoryS=0,speedMemoryS=0;
    float apply(float sigma)const{return hypotf(floor,scale*sigma);}
};
static constexpr NoiseTrial memoryTrials[]={
    {},{0,1,20,15,6},{0,1,20,40,6},{0,1,20,40,15},{0,1,20,40,40},{0,1,20,15,15}
};
static constexpr NoiseTrial noiseTrials[]={
    {0,1,12,6},{10,1,12,6},{20,1,12,6},{40,1,12,6},{0,2,12,6},{10,2,12,6},
    {0,1,20,6},{0,1,30,6},{0,1,12,15},{0,1,12,45},{0,1,20,15},{}
};
static void deliver(const Fix& f,Time now,NoiseTrial noise={}){
    auto e=f.epoch();RideReading r{};r.raw=book.project(f.lon*1.e-7,f.lat*1.e-7);
    r.tick=e.ms;r.utc=e.utc;r.tod=f.utc%86400000;r.sigma=noise.apply(e.sigmaM);r.latE5=e.lat;r.lonE5=e.lon;
    r.kmh=e.kmh;r.fromPhone=e.phone;r.course={e.courseEast,e.courseNorth};r.uncertainty=e.uncertainty;
    binding::receiverCentre=r.raw;binding::hasFix=true;
    binding::cardObserve(r,false,false,uint32_t(now));settle(uint32_t(now));
}
// Ablation uses the full badge filter with fixed search instants.
static void select(const Trial& t,int dwellArm=-1,NoiseTrial noise={},int vectorArm=-1,
                   const ridebook::DarwinPrior* prior=nullptr,const BranchNoise* model=nullptr){
    binding::cardRide.reset();binding::cardNet.reset();binding::hasFix=false;
    binding::awayFromGraph=binding::awayFromTable=false;
    assert(binding::allocateJourney());auto& j=*binding::cardRide;j.bind(atlas.timetableId());
    j.passage.progressPrior(prior);
    if(model)j.passage.branchNoise(*model);
    history::Input in{};in.kind=history::Input::Rider;in.flags=1;in.when=t.decision;in.utc=t.decision/1000;
    auto& h=t.train.match.at;auto& c=in.choice;c.table=t.train.source;c.day=h.key.day;c.run=h.key.run;
    c.sequence=h.seq;c.edition=ridebook::record_crc((const uint8_t*)atlas.timetableId(),64);
    bool partial=false;atlas.beginFrame();assert(RecordedChoice::apply(j,atlas.rideFiles(),in,partial) && !partial);end();
    if(dwellArm>=0)for(unsigned i=0;i<j.passage.branches();++i){
        auto& b=j.passage.branch(i);
        auto n=b.fusion.tuning();
        if(dwellArm==0)n.dwell={};
        if(dwellArm==1)n.dwell.future=0;
        if(dwellArm<3)n.meets=nullptr;
        b.fusion.reset(n);
    }
    if(noise.mapM){
        auto model=j.passage.positionNoise(!t.seed->local);
        model.mapM=noise.mapM;model.memoryS=noise.memoryS;model.speedMemoryS=noise.speedMemoryS;
        j.passage.positionNoise(!t.seed->local,model);
    }
    if(vectorArm>=0)velocity_trial::setCourse(j.passage,!t.seed->local,vectorArm);
    deliver(*t.seed,t.decision,noise);
}
// Diagnostics only. The reference never enters the router or the filter.
// Distance to the nearest point of any resident timetable curve, including
// the second alignment. Clip the chords at the actual ends of each leg.
static float routeDistance(CardPassage& passage,field::V ref,int branch=-1){
    float east=phone::eastScale(ref),best=INFINITY;
    auto offset=[&](sd::CurveVertex p){
        auto v=RailChart::fine(p.x,p.y)-ref;v.x*=east;return v;
    };
    for(unsigned k=0;k<passage.branches();++k){
        if(branch>=0 && unsigned(branch)!=k)continue;
        auto& b=passage.branch(k);
        for(unsigned j=0;j+1<b.tt.stations;++j){
            auto& leg=b.legs[j];
            auto first=leg.chord(0),last=leg.chord(leg.lengthCm());
            if(!first || !last)continue;
            for(auto p=first;p<=last;++p){
                auto a=offset(p[0]),d=offset(p[1])-a;
                auto lo=std::max(leg.startCm(),p[0].cm);
                auto hi=std::min(leg.startCm()+leg.lengthCm(),p[1].cm);
                if(hi<=lo)continue;
                float length=p[1].cm-p[0].cm;
                float t=std::clamp(-field::dot(a,d)/std::max(1.e-9f,field::dot(d,d)),
                                   (lo-p[0].cm)/length,(hi-p[0].cm)/length);
                auto delta=a+d*t;
                best=std::min(best,field::dot(delta,delta));
            }
        }
    }
    return sqrtf(best);
}
// Host counterfactual only. Keep the release clock, track odds, measured
// stands and search times fixed. Vary position along each possible rail.
struct Footprint {
    struct Sections {
        ridebook::PlatformTracks rows[5];
        unsigned n=1;
        unsigned count()const{return n*rows[0].count();}
        auto point(unsigned i)const{return rows[i/rows[0].count()].point(i%rows[0].count());}
    } tracks;
    ridebook::TrackLaw base;
    float probability(unsigned i)const{
        // Symmetric binomial quadrature with mean zero and variance sigma².
        static constexpr float weights[]={1.f/16,4.f/16,6.f/16,4.f/16,1.f/16};
        unsigned n=base.tracks.count();
        return base.probability(i%n)*(tracks.n==1?1:weights[i/n]);
    }
    static ridebook::PlatformTracks section(ridebook::PlatformTracks t,float shift){
        if(!shift)return t;
        auto test=t;test.shift=shift;
        float length=fabsf(shift);
        for(unsigned i=0;i<t.count();++i)length=std::min(length,float(*test.extent(i)));
        float lo=0,hi=std::copysign(length,shift);
        auto pick=t.along(t.start()+hi);
        if(pick.count())return pick;
        // Curves can bring adjacent rails together before the first switch.
        for(int i=0;i<10;++i){
            float mid=.5f*(lo+hi);
            if(t.along(t.start()+mid).count())lo=mid;else hi=mid;
        }
        return t.along(t.start()+lo);
    }
};
static Footprint spreadTracks(const MapEstimate& e,unsigned i,float s){
    auto law=forecastTracks(e,i,s);
    Footprint trial{{{law.tracks}},law};
    auto& p=binding::cardRide->passage;
    if(!law.tracks.count() || law.tracks.shift || e.axes.graph!=&p)return trial;
    auto& b=p.branch(e.axes.origin[i].id);
    if(!b.anchor.fix.utc)return trial;
    float sigma=std::min(b.fusion.tuning().stopSigma,.1f*fabsf(s-b.anchor.measured()));
    if(sigma>0){
        trial.tracks.n=5;
        for(int k=-2;k<=2;++k)trial.tracks.rows[k+2]=Footprint::section(law.tracks,k*sigma);
    }
    return trial;
}
static void snapshot(MapEstimate& e,ridebook::PositionDensity& law,uint32_t now){
    for(unsigned k=0;;++k){
        assert(k<100);binding::cardPosition(e,law,now);
        if(!binding::cardNet || !binding::europeanTrack() || !binding::cardNet->due(now))break;
        settle(now);e={};
    }
}
#include "gap_trace.h"
// Keep the conditional score distinct from the known fraction which
// fell outside the graph. The proposal count is NOT a probability.
static void support(const MapEstimate& e,unsigned leg,Time utc){
    auto& j=*binding::cardRide;
    auto d=e.density();
    float local=0,area=0;
    if(d)for(unsigned i=0;i<d->n;++i){
        float p=d->paths[i].mass/d->total;
        if(e.axes.plane(i))area+=p;
        else if(e.axes.local(i) || !e.axes.dated)local+=p;
    }
    printf("Support %u %lld %u %u %u %u %u %u %u %.8g %.8g %.8g\n",leg,(long long)utc,
           rail_limits::variant,unsigned(j.manual),j.passage.generation(),j.page.total,
           j.passage.branches(),e.axes.dated,d?d->n:0,d?d->omittedMass:0,local,area);
}
template<auto Tracks=forecastTracks> static void score(const MapEstimate& e,const Target& ref,int station){
    if(!e.visible()){puts(" missing");return;}
    auto& law=*e.density();
    ridebook::EnergyCloud<rail_limits::variant?4096:FlightForecast::Capacity> cloud;double rank=0,total=0;
    double radius=field::norm(e.pose.p-ref.xy)/ref.sigma;
    // Signed ranks use a common pair of axes for ALL forecast points.
    // The local tangent is a map projection, not distance around a curve.
    auto u=e.pose.d;auto length=field::norm(u);
    u=u*(length>0?1/length:NAN);
    double along=0,across=0;
    auto cdf=[&](double z){return .5*std::erfc(-z/(std::sqrt(2.)*ref.sigma));};
    bool good=forecastPoints<false,Tracks>(e,[&](unsigned j,float s){return e.axes.at(j,s).p;},
        [&](unsigned,float x,float y,float p){
            rank+=p*range_replay::disk(radius,hypot(x-e.pose.p.x,y-e.pose.p.y)/ref.sigma);total+=p;
            double dx=ref.xy.x-x,dy=ref.xy.y-y;
            along+=p*cdf(dx*u.x+dy*u.y);
            across+=p*cdf(dy*u.x-dx*u.y);
            return cloud.add(x,y,p);
        });
    if(!good){
        fprintf(stderr,"Projection invalid: paths=%u area=%u points=%u total=%g\n",law.n,e.axes.area,cloud.size(),total);
        puts(" invalid");return;
    }
    auto value=cloud.score(ref.xy.x,ref.xy.y,ref.sigma);assert(value.valid() && fabs(total-1)<.00011);
    auto& passage=binding::cardRide->passage;
    float waiting=0;
    for(unsigned j=0;j<law.n;++j)waiting+=law.paths[j].atStop*law.paths[j].mass/law.total;
    printf(" %d %.5f %.8f %d %.5f %.5f %.3f %.3f %.3f %.4f\n",
           law.partial,value.observed,rank/total,station,along/total,across/total,waiting,
           ref.speed,routeDistance(passage,ref.xy),ref.sigma);
}
static void evaluate(unsigned leg,const Trial& t,const Data& d,Time until,int warmup){
    auto start=t.arrive-90000,finish=std::min(until,t.arrive+240000);
    std::vector<Target> refs;
    for(auto& r:d.targets)if(r.utc>=start && r.utc<finish)refs.push_back(r);
    printf("Call %u %u %lld %lld %zu\n",leg,t.seq,(long long)((t.arrive-t.decision)/1000),(long long)((t.depart-t.arrive)/1000),refs.size());
    Time starts[]={0,t.decision+60000,t.arrive-120000,start,t.arrive-60000,t.arrive-30000,
                   t.arrive,t.arrive+30000,t.depart+30000};
    unsigned arm=0;
    for(auto at:starts){
        // The leg boundary censors late outcomes. Never look up a fix
        // beyond that boundary for a search that crosses it.
        auto fix=at && at+15000<until?d.search(at,warmup):nullptr;
        // A fixed response deadline prevents the emulator from using a
        // position or the success of the request before the window closes.
        bool sent=false;select(t);
        for(auto& r:refs){
            if(!sent && fix && r.utc>=at+15000){deliver(*fix,at+15000);sent=true;}
            auto delta=r.xy-t.site;
            delta.x*=cosf(RailChart::latitude(t.site)*.01745329252f)/.680720869f;
            printf("Score %u %u %u %d %lld %lld %d %d %lld",leg,t.seq,arm,r.badge,
                   (long long)r.utc,(long long)(r.utc-t.arrive),field::norm(delta)<=500.f,sent,
                   (long long)(r.utc-(sent?fix:t.seed)->utc));
            ridebook::PositionDensity law;MapEstimate e;snapshot(e,law,r.utc);
            score(e,r,int(t.seq));
        }
        ++arm;
    }
}
// Outage stress test. The next window can move only on the basis of
// observations already delivered. Deferring a search moves the cooldown
// for every subsequent search, even if the phone returns no position.
static Time reserve(Time due,int lead){
    auto& j=*binding::cardRide;
    if(!lead || !j.passage.ready())return due;
    j.times.update(j.passage,uint32_t(due));
    for(unsigned i=0;i<j.times.count;++i){
        Time eta=1000*Time(j.times.at(j.times.first+i).arrival);
        if(eta<=due)continue;
        Time wait=eta-lead-due;
        return wait>0 && wait<=120000?due+wait:due;
    }
    return due;
}
// Use only the clock as it stood when the search became affordable.
// Never borrow time from the phone's cooldown, even after an empty reply.
static Time afterCall(Time due,int lag){
    auto& j=*binding::cardRide;
    if(!lag || !j.passage.ready())return due;
    j.times.update(j.passage,uint32_t(due));
    for(unsigned i=0;i<j.times.count;++i){
        auto c=j.times.at(j.times.first+i);
        if(!c.departure)continue;
        Time at=Time(c.departure)*1000+lag;
        if(at>=due)return at-due<=120000?at:due;
    }
    return due;
}
// Compare the previous badge rule and the on-device value model on the
// same empty local receiver. Never hand a check a fix from the continuous
// recorder: a sleeping phone would only have the already shared sample.
struct PolicyReplay {
    phone::Requests planner;
    eco::Policy eco;
    unsigned checks=0,offers=0;
    phone::SearchWindow window;
    bool plan=false;
    uint32_t next(uint32_t now) const{
        return std::max(2000u,std::min(planner.gps.remaining(now),planner.checkWait(now)));
    }
    phone::Decision::Action decide(bool value,Time now,Time last){
        MapEstimate e;static ridebook::PositionDensity law;
        binding::cardPosition(e,law,uint32_t(now));
        auto& f=e.train.point;
        eco::Scene s;s.visible=e.visible();s.model=f.ok && !e.train.pastEnd;
        s.mps=std::max(0.f,e.pose.v);
        if(s.model){
            s.call=f.next;s.platform=f.platform;s.chain=f.chain;s.dir=f.dir;
            s.sigma=e.train.positionSpread;s.speedSigma=e.train.speedSpread;
            binding::cardEndurance(s,eco,uint32_t(now));
        }
        auto age=uint32_t(now-last);
        if(!value){
            bool useful=!s.visible || !s.model || !std::isfinite(s.sigma) || s.sigma>=300;
            return !planner.gps.remaining(now) && eco::phoneOpening(s) &&
                (age>=600000 || (useful && age>=60000))?phone::Decision::Search:phone::Decision::Wait;
        }
        auto d=planner.decide(now,age,s,phone::prediction(e),eco.surpriseLevel(now));
        if(plan){
            auto offer=window.plan(d,planner,&binding::cardRide->passage,e,now,age,false);
            if(offer.saving>0){
                ++offers;
                printf("Offer %lld %u %.3f %.3f\n",(long long)now,offer.wait,offer.saving,d.risk);
            }
        }
        return d.action;
    }
    void before(const Fix& f){
        MapEstimate e;static ridebook::PositionDensity law;
        binding::cardPosition(e,law,uint32_t(f.utc));
        eco.note(f.utc,phone::surprise(e,book.project(f.lon*1.e-7,f.lat*1.e-7),f.epoch().sigmaM,f.speed));
    }
};
static bool sequence(unsigned leg,const Leg& l,const Data& d,int warmup,int first,char experiment,bool orderTest){
    bool footprints=experiment=='F',policies=experiment=='P' || footprints,dwell=experiment=='D';
    // The common seed represents a local fix. The phone is available for
    // its first request after a specified residual cooldown.
    bool memory=experiment=='R';
    bool local=memory || experiment=='L' || experiment=='V',noiseTest=memory || experiment=='L' || experiment=='G';
    bool vectorTest=experiment=='V' || experiment=='C',departure=experiment=='H';
    bool motion=experiment=='M' || experiment=='K' || experiment=='J';
    const auto& inputs=local?d.local:d.phone;
    auto it=std::lower_bound(inputs.begin(),inputs.end(),l.begin,[](auto& f,Time u){return f.utc<u;});
    if(it==inputs.end() || it->delivered>=l.until){printf("Unseeded %u\n",leg);return false;}
    Trial t;t.seed=&*it;t.decision=it->delivered;t.train=l.train;
    std::vector<std::pair<unsigned,field::V>> stops;
    atlas.beginFrame();assert(lookup.begin(atlas.rideFiles()));
    for(unsigned j=0;j<t.train.run.count;++j){
        StopName stop;ridebook::DatedCall c;uint32_t id;
        assert(lookup.readCall(t.train,int(j)-t.train.match.at.seq,stop,c,id));
        if(!(c.flags&2) && stop.mapped())stops.emplace_back(j,RailChart::point(stop.lon,stop.lat));
    }
    end();
    // A footprint comparison uses one scheduler and one frozen estimate.
    // Running two separate filter histories can change a later deadline.
    assert(!orderTest || motion);
    int arms=departure?5:orderTest?9:vectorTest?int(velocity_trial::Count):
             memory?int(std::size(memoryTrials)):noiseTest?int(std::size(noiseTrials)):
             footprints?1:(dwell || motion)?4:policies?2:3;
    for(int arm=0;arm<arms;++arm){
        int lead=motion || vectorTest || noiseTest || dwell || !arm?0:arm==1?90000:30000;
        bool value=policies && (footprints || arm==1);
        auto noise=memory?memoryTrials[arm]:noiseTest?noiseTrials[arm]:NoiseTrial{};
        select(t,dwell?arm:-1,noise,vectorTest?arm:-1);PolicyReplay policy;
        velocity_trial::Pairs turns;
        auto pair=[&](const Fix& f){
            if(!vectorTest || arm<velocity_trial::Bends)return;
            auto e=f.epoch();
            turns.observe(binding::cardRide->passage,e.ms,e.courseEast,e.courseNorth,f.speed,arm);
        };
        pair(*t.seed);
        auto next=it+1;
        auto nextLocal=[&](){return next==inputs.end()?l.until:next->delivered;};
        Time last=t.seed->utc,due=local?nextLocal():t.decision+first,at=0;
        unsigned requests=0,hits=local?1:0,held=0; // Include the first local reading in the input count.
        CardTurn filter;unsigned outcomes[5]={};
        // The extra arms hold the turns until the search has returned.
        // Arm 8 applies an exactly flat likelihood on the original clock.
        bool batch=orderTest && arm>=4 && arm<=7;
        if(orderTest && arm==7)filter.model.power*=.1f;
        if(orderTest && arm==8)filter.model.coupled=0;
        std::vector<const Turn*> pending;
        auto observe=[&](const Turn& turn){
            auto reading=turn.measurement;
            if(arm==3 || arm==6)reading.rightDeg=-reading.rightDeg;
            ++outcomes[filter.observe(binding::cardRide->passage,reading)];
        };
        auto turn=std::lower_bound(d.turns.begin(),d.turns.end(),t.decision,
            [](auto& r,Time at){return r.start<at;});
        Time window=0;
        // The deadlines run through gaps in both reference streams.
        auto target=std::lower_bound(d.targets.begin(),d.targets.end(),t.decision,
            [](auto& r,Time now){return r.utc<now;});
        for(Time now=t.decision;now<l.until;){
            if(now==due){
                if(local){
                    pair(*next);deliver(*next,now,noise);last=next->utc;++next;++hits;due=nextLocal();
                }else if(departure){
                    at=arm==1?reserve(now,30000):arm==4?now+60000:
                        afterCall(now,arm==2?30000:arm==3?90000:0);
                    held+=at>now;due=l.until;window=at;
                    printf("Request %u %d %lld %lld\n",leg,arm,(long long)now,(long long)at);
                }else if(!policies){at=reserve(now,lead);held+=at>due;due=l.until;window=at;}
                else{
                    auto action=policy.decide(value,now,last);
                    if(action==phone::Decision::Search){
                        policy.planner.start(phone::Locate,now);at=now;due=l.until;
                    }else if(action==phone::Decision::Check){
                        ++policy.checks;
                        policy.planner.start(phone::CheckCache,now);
                        policy.planner.result(phone::CheckCache,now+3000,true,false,1);
                        due=now+3000;
                    }else{
                        due=now+policy.next(now);
                    }
                }
            }
            if(at && now==at+15000){
                ++requests;
                auto fix=d.search(at,warmup);
                for(auto turn:pending)if(!fix || turn->end<=fix->utc)observe(*turn);
                if(fix){
                    if(value)policy.before(*fix);
                    pair(*fix);deliver(*fix,now,noise);last=fix->utc;++hits;
                }
                for(auto turn:pending)if(fix && turn->end>fix->utc)observe(*turn);
                pending.clear();
                policy.planner.result(phone::Locate,now,true,fix,0,fix?phone::Acquired:phone::NoFix);
                due=now+(value?policy.next(now):600000);at=0;
            }
            while(motion && turn!=d.turns.end() && turn->ready==now){
                bool restricted=arm==1 || arm==4;
                if(arm && (!restricted || (turn->start>=window && turn->end<=window+15000))){
                    if(batch && at)pending.push_back(&*turn);
                    else observe(*turn);
                }
                ++turn;
            }
            while(target!=d.targets.end() && target->utc==now){
                auto& r=*target++;float nearest=INFINITY;int station=-1;
                for(auto [seq,site]:stops){
                    auto delta=r.xy-site;delta.x*=cosf(RailChart::latitude(site)*.01745329252f)/.680720869f;
                    float distance=field::norm(delta);
                    if(distance<nearest){nearest=distance;station=int(seq);}
                }
                if(dwell){
                    auto& p=binding::cardRide->passage;
                    for(unsigned i=0;i<p.branches();++i){
                        auto n=p.branch(i).fusion.tuning();
                        assert(n.dwell.enabled()==bool(arm) && (arm!=1 || !n.dwell.future));
                        assert(n.meets==(arm<3?nullptr:p.branch(i).context.traffic()));
                    }
                }
                ridebook::PositionDensity law;MapEstimate e;snapshot(e,law,now);
                auto header=[&](int index){
                    auto label=departure?"Departure":vectorTest?(local?"BadgeVector":"PhoneVector"):
                               experiment=='K'?"Course":experiment=='J'?"Handling":motion?"Turn":memory?"Memory":local?"Local":
                               noiseTest?"GPS":footprints?"Footprint":dwell?"Dwell":policies?"Policy":"Budget";
                    printf("%s%s %u 0 %d %d %lld 0 %d %u %lld",orderTest?"Order":"",label,leg,index,r.badge,(long long)now,
                           nearest<=500,hits,(long long)(now-last));
                };
                header(arm);score(e,r,station);
                if(footprints){header(1);score<spreadTracks>(e,r,station);}
            }
            now=std::min(due,at?at+15000:l.until);
            if(target!=d.targets.end())now=std::min(now,target->utc);
            if(motion && turn!=d.turns.end())now=std::min(now,turn->ready);
        }
        if(vectorTest && arm==velocity_trial::Bends)printf("VectorPairs %u %u %u\n",leg,turns.applied,turns.unavailable);
        if(motion)printf("Turns %d %u %u %u %u %u\n",arm,outcomes[0],outcomes[1],outcomes[2],outcomes[3],outcomes[4]);
        printf("Cost %u %d %u %u %u\n",leg,arm,requests,hits,policies?policy.checks:held);
        if(footprints)printf("Cost %u 1 %u %u %u\n",leg,requests,hits,policy.checks);
    }
    return true;
}
// Measure along the geography used by the badge. A GTFS stop coordinate
// can be beside the railway. At a reversal use the incoming tangent at
// the call, and flip the sign for the next pair of calls.
static void offsets(unsigned index,const Leg& l,const Data& data){
    static CardPassage passage;
    auto& t=l.train;
    auto files=atlas.rideFiles();
    atlas.beginFrame();assert(lookup.begin(files));
    int previous=-1;
    for(unsigned i=0;i<t.run.count;++i){
        StopName stop;ridebook::DatedCall c;uint32_t id;
        assert(lookup.readCall(t,int(i)-t.match.at.seq,stop,c,id));
        if(c.flags&2)continue;
        int from=previous;previous=i;
        sd::Hit h=t.match.at;h.seq=from<0?i:unsigned(from);
        CardTrain start;passage.clear();
        if(!stop.mapped() || !lookup.board(t.source,h,start))continue;
        passage.prepare(files,lookup,start,true);
        if(!passage.ready() || passage.firstCall()>i)continue;
        auto& b=passage.branch(0);auto j=i-passage.firstCall();
        if(j>=b.tt.stations)continue;
        float s=b.tt.anchors[j].chain;
        auto at=[&](float delta){return passage.trace({0,1,0},s+delta).p;};
        auto centre=at(0),in=centre-at(-60),out=at(60)-centre;
        float scale=phone::eastScale(centre);
        in.x*=scale;out.x*=scale;
        float before=field::norm(in),after=field::norm(out);
        if(std::max(before,after)<1)continue;
        float turn=before>1 && after>1?field::dot(in,out)/(before*after):0;
        auto forward=before>1?in*(1/before):out*(1/after);
        auto tracks=b.tt.tracks.at(s);
        printf("Stop %u %u %d %.3f %.3f %.6f %.6f %.6f %.3f %u",index,i,from,centre.x,centre.y,
               scale,forward.x,forward.y,turn,tracks.count());
        if(tracks.count())printf(" %.7f %.7f",tracks.nx(),tracks.ny());
        for(unsigned k=0;k<tracks.count();++k){
            auto p=tracks.point(k);auto e=tracks.extent(k);
            printf(" %.3f %.3f %d %d %d %d",p.east,p.north,e[0],int8_t(e[1]),e[2],int8_t(e[3]));
        }
        printf(" %s\n",stop.name);
    }
    end();
    auto sample=[&](char kind,Time utc,field::V xy,float speed,float sigma){
        if(utc>=l.begin && utc<l.until)
            printf("Offset %u %c %lld %.3f %.3f %.3f %.3f\n",index,kind,(long long)utc,xy.x,xy.y,speed,sigma);
    };
    for(auto& f:data.phone)sample('P',f.utc,book.project(f.lon*1.e-7,f.lat*1.e-7),f.speed,f.radius/1.5096f);
    for(auto& r:data.targets)sample(r.badge?'B':'R',r.utc,r.xy,r.speed,r.sigma);
}
struct DiscoveryTrial {
    const char* name;ridebook::DiscoveryNoise model;float power=1;
    ridebook::DepartureNoise departure{};
    unsigned budget=2;
    bool serviceDiagnostics=false;
    float serviceFixPower=1;
    ridebook::Disruption disruption{};
    ridebook::SharedPace pace{};
    bool tracks=false,traceSupport=false;
    ridebook::EpisodeNoise episodes{};
    bool searchOnly=false,ignoreQuality=false;
    void configureFan()const{
        if(!binding::cardNet)return;
        bool timed=binding::timedPath();
        binding::cardNet->departureNoise(timed?ridebook::DepartureNoise{}:departure);
        binding::cardNet->episodeNoise(searchOnly && timed?ridebook::EpisodeNoise{}:episodes);
    }
    BranchNoise tuning()const{
        BranchNoise n;n.passagePower=power;n.serviceFixPower=serviceFixPower;
        n.disruption=disruption;n.pace=pace;n.conditionalTracks=tracks;return n;
    }
    void apply(CardJourney& j)const{
        j.discoveryNoise(model);j.passage.serviceBudget(budget);
        if(std::getenv("LILY_TEST_DUAL"))j.passage.dispatch=bothClocks;
        j.passage.branchNoise(tuning());
    }
};
static constexpr DiscoveryTrial interruptions[]={
    {"all",{0,0},1,ridebook::departureTrial(),CardPassage::Limit,true},
    {"instant",{0,0},1,ridebook::departureTrial(),CardPassage::Limit,true,1,{.08f,0}},
    {"persistent",{0,0},1,ridebook::departureTrial(),CardPassage::Limit,true,1,{.08f}},
    {"clearance",{0,0},1,ridebook::departureTrial(),CardPassage::Limit,true,1,BranchNoise::jointTrial().disruption}
};
static constexpr DiscoveryTrial shared[]={
    interruptions[0],
    {"late",{0,0},1,ridebook::departureTrial(),CardPassage::Limit,true,1,interruptions[3].disruption,{.4f,600,600}},
    {"shared",{0,0},1,ridebook::departureTrial(),CardPassage::Limit,true,1,{},{.4f}},
    {"queue",{0,0},1,ridebook::departureTrial(),CardPassage::Limit,true,1,
     BranchNoise::jointTrial().disruption,BranchNoise::jointTrial().pace}
};
static constexpr DiscoveryTrial searches[]={
    {"all",{0,0}},{"pace",{.9f,0}},{"platform",{0,8}},{"combined",{.9f,8}},
    {"temper",{0,0},.5f},{"mild",{.9f,8},.5f},{"flat",{.9f,8},0},
    {"wait",{0,0},1,{.45f}},{"leave",{0,0},1,{.8f}},
    {"empirical",{0,0},1,ridebook::departureTrial()},{"neutral",{0,0}}
};
// Start with an empty badge. Only the time window reaches the trial:
// even a service name or an adjusted start from Leg::identify leaks the answer.
#include "service_trace.h"
#include "motion_trial.h"
static void automatic(unsigned leg,Time begin,Time until,const Data& d,int warmup,int offset,DiscoveryTrial test,
                      bool diagnose=false,const ridebook::DarwinPrior* progress=nullptr,unsigned activity=0){
    binding::cardRide.reset();binding::cardNet.reset();binding::hasFix=false;
    binding::awayFromGraph=binding::awayFromTable=false;binding::receiverCentre={};
    assert(binding::allocateJourney());auto& j=*binding::cardRide;j.bind(atlas.timetableId());
    test.apply(j);j.passage.progressPrior(progress);
    static FlightRow rows[RouteAudit::Slots];
    RouteAudit audit;
    if(test.serviceDiagnostics){audit.buffer=rows;j.passage.audit=&audit;}
    Time last=0,start=begin+1000*offset;
    MotionTrial motion(activity,d,begin,start,until);
    for(auto& r:d.targets)if(!r.badge && r.utc>=begin && r.utc<until){
        while(start+15000<=r.utc){
            auto f=d.search(start,warmup);
            if(activity){test.configureFan();motion.advance(start+15000,f?f->utc:0);}
            if(f){
                auto before=atlas.readBytes;
                auto sample=*f;
                if(test.ignoreQuality)sample.uncertainty={};
                deliver(sample,start+15000);last=f->utc;
                if(activity){test.configureFan();motion.advance(start+15000);}
                if(test.serviceDiagnostics){
                    auto& p=j.passage;
                    assert(!audit.lost);
                    for(unsigned i=0;i<audit.pending;++i){
                        auto& row=rows[i];
                        if(diagnose)proposals(leg,row);
                        if(row.kind!=FlightRow::Odds || row.flags!=RouteAudit::PhoneFix ||
                           (row.sigma&RouteAudit::Bootstrap))continue;
                        RouteAudit::Change m;
                        std::memcpy(&m,reinterpret_cast<uint8_t*>(&row)+24,sizeof m);
                        printf("Factor %s %u %u %u %u %.6g %.6g %.6g %.6g %.6g\n",test.name,leg,row.utc,
                               m.generation,row.view?row.view&15:1,m.before,m.after,m.first,m.second,m.position);
                    }
                    audit.pending=0;
                    for(unsigned i=0;i<p.branches();++i){
                        auto& b=p.branch(i);auto& key=b.trip.selected;
                        unsigned rank=0;
                        while(rank<j.page.n && !ridebook::sameRun(j.page.trains[rank].key(),key))++rank;
                        if(test.tracks)printf("Alignment %s %u %lld %d %u %.8g %.8g\n",test.name,leg,(long long)start,
                                              key.run,key.date,p.localGiven(i),p.localProbability());
                        printf("Window %s %u %lld %u %u %d %u %u %d %.8g %u %u %s\n",test.name,leg,(long long)start,
                               p.generation(),i,key.run,key.date,rank,rank<j.page.n?j.page.trains[rank].match.score:-1,
                               p.probability(i),b.anchor.fix.utc,b.tt.stations,rank<j.page.n?j.page.trains[rank].label:"-");
                    }
                }
                printf("Received %s %u %lld %lld %u %u %u %llu\n",test.name,leg,(long long)start,(long long)last,
                       j.visits(),j.page.total,j.passage.branches(),(unsigned long long)(atlas.readBytes-before));
            }
            start+=600000;
        }
        assert(!j.manual && !j.connection.active);
        test.configureFan();
        if(activity)motion.advance(r.utc);
        MapEstimate e;ridebook::PositionDensity law;
        snapshot(e,law,uint32_t(r.utc));
        if(diagnose)components(leg,audit.queries,e,r);
        if(test.traceSupport){support(e,leg,r.utc);gapTrace(e,leg,r);}
        printf("Recorded %s %u %lld %lld",test.name,leg,(long long)r.utc,last?(long long)(r.utc-last):-1LL);
        score(e,r,-1);
    }
    if(activity)motion.report(leg,test.name);
    j.passage.audit=nullptr;
}
// No labels reach an automatic run. Only the rider arm receives a train
// and a common seed. Advance the request clock even across reference gaps.
static bool windows(unsigned index,const Leg& leg,const Data& d,int warmup,int offset,bool pinned,bool field){
    Trial seed;
    if(pinned){
        auto it=d.lower(leg.begin);
        if(it==d.phone.end() || it->delivered>=leg.until)return false;
        seed.seed=&*it;seed.decision=it->delivered;seed.train=leg.train;
    }
    Time from=pinned?seed.decision:leg.begin;
    const char* labels[]={"all","window","splits","stations","portals"};
    const char* live[]={"all","queue","junction","late","delayed"};
    for(unsigned arm=0;arm<std::size(labels);++arm){
        binding::receiverCentre={};
        auto& control=field && arm?shared[arm<=2?3:1]:interruptions[0];
        auto model=control.tuning();
        if(pinned)select(seed,-1,{},-1,nullptr,&model);
        else{
            binding::cardRide.reset();binding::cardNet.reset();binding::hasFix=false;
            binding::awayFromGraph=binding::awayFromTable=false;
            assert(binding::allocateJourney());binding::cardRide->bind(atlas.timetableId());
        }
        control.apply(*binding::cardRide);
        PolicyReplay p;p.plan=field?(arm==2 || arm==4):arm!=0;
        if(field)p.window=phone::SearchWindow::field();
        else{
            if(arm==2 || arm==3)p.window.portal=0;
            if(arm==2 || arm==4)p.window.releaseM=0;
            if(arm==3 || arm==4)p.window.splitM=0;
        }
        Time last=pinned?seed.seed->utc:0,next=from+1000*offset,start=0;
        unsigned requests=0,hits=0;
        auto it=std::lower_bound(d.targets.begin(),d.targets.end(),from,[](auto& r,Time at){return r.utc<at;});
        for(Time now=from;now<leg.until;){
            control.configureFan();
            if(now==next){
                if(start){
                    auto f=d.search(start,warmup);
                    if(f){p.before(*f);deliver(*f,now);last=f->utc;++hits;}
                    p.planner.result(phone::Locate,now,true,f,0,f?phone::Acquired:phone::NoFix);
                    next=now+p.next(now);start=0;
                }else{
                    auto action=p.decide(true,now,last?last:now-600000);
                    if(action==phone::Decision::Search){
                        p.planner.start(phone::Locate,now);start=now;next=now+15000;++requests;
                        printf("Start %u %u %lld\n",index,arm,(long long)now);
                    }else if(action==phone::Decision::Check){
                        ++p.checks;p.planner.start(phone::CheckCache,now);
                        p.planner.result(phone::CheckCache,now+3000,true,false,1);
                        next=now+3000;
                    }else next=now+p.next(now);
                }
            }
            while(it!=d.targets.end() && it->utc==now){
                auto& r=*it++;if(r.badge)continue;
                MapEstimate e;ridebook::PositionDensity law;
                snapshot(e,law,uint32_t(now));
                printf("Recorded %s %u %lld %lld",field?live[arm]:labels[arm],index,
                       (long long)now,last?(long long)(now-last):-1LL);
                score(e,r,-1);
            }
            now=it==d.targets.end()?next:std::min(next,it->utc);
        }
        printf("Cost %u %u %u %u %u %u\n",index,arm,requests,hits,p.checks,p.offers);
    }
    return true;
}
enum class Campaign { Standard, Wide, Power, Disruption, Pace, Plan, Field, Bank, FieldReplay, Gaps, Reference, Regimes, Clocks, Activity, Platforms };
static constexpr DiscoveryTrial production(const char* name,bool tracks=BranchNoise::clockTrial().conditionalTracks){
    auto test=shared[3];test.name=name;test.tracks=tracks;
    test.disruption=BranchNoise::clockTrial().disruption;
    test.episodes=ridebook::searchCycle;test.searchOnly=true;
    return test;
}
#include "platform_trial.h"
static auto regimes(){
    auto trial=[](const char* name,bool service,float onset){
        auto t=production(name);t.serviceDiagnostics=false;
        // Reconstruct the pre-interruption control for the factorial trial.
        t.episodes={};t.searchOnly=false;
        t.disruption.episodes=service?ridebook::serviceCycle:ridebook::EpisodeNoise{};
        if(onset)t.episodes={onset,60,.35f};
        return t;
    };
    auto search=trial("search-cycle",false,0);
    search.episodes=ridebook::searchCycle;search.searchOnly=true;
    auto split=search;split.name="split-cycle";split.disruption.episodes=ridebook::serviceCycle;
    return std::array<DiscoveryTrial,6>{{trial("all",false,0),trial("timed-cycle",true,0),
                                        trial("local-cycle",false,900),trial("cycle",true,900),search,split}};
}
static auto clocks(){
    // Same fixes, service search and references in each arm. Vary only
    // the reported errors and which clock can carry the interruption.
    auto fixed=production("all");fixed.serviceDiagnostics=false;
    fixed.episodes={};fixed.disruption.episodes={};fixed.ignoreQuality=true;
    auto measured=fixed;measured.name="quality";measured.ignoreQuality=false;
    auto search=measured;search.name="search";search.episodes=ridebook::searchCycle;
    auto split=search;split.name="split";split.disruption.episodes=ridebook::serviceCycle;
    return std::array<DiscoveryTrial,4>{{fixed,measured,search,split}};
}
// Use the same controls and timing laws for real and simulated exchanges.
struct GapTrial {DiscoveryTrial trial;const ridebook::DarwinPrior* prior=nullptr;};
static const GapTrial gaps[]={
    {production("all",false)},
    {production("tracks")},
    {production(timing_trial::relative.name),&timing_trial::relative.model},
    {production(timing_trial::increment.name),&timing_trial::increment.model},
    {production(timing_trial::restriction.name),&timing_trial::restriction.model}
};
static int run(Campaign campaign=Campaign::Standard){
    atlas.beginFrame();assert(atlas.open(dem));end();
    binding::sdOnly=binding::replay.running=true;binding::view=View::Rail;
    int warmup,first;unsigned count;
    bool activity=campaign==Campaign::Activity;
    if(activity){
        if(std::cin.get()!='D' || std::cin.get()!=' ')return 2;
    }
    bool orderTest=std::cin.peek()=='B';
    if(orderTest)std::cin.get();
    char experiment=char(std::cin.peek());
    if(std::strchr("AHPDOFGLMKJVCR",experiment))std::cin.get();
    assert(std::cin>>warmup>>first>>count && warmup>=0 && warmup<15000 && first>=-1 && count);
    std::vector<Leg> legs(count);
    for(auto& l:legs)assert((std::cin>>l.begin>>l.until>>l.source>>l.run>>l.day>>std::quoted(l.label)) && l.begin<l.until);
    Data d;d.read(activity);unsigned total=0;
    if(campaign==Campaign::Platforms){
        if(experiment!='A' || orderTest || first || !d.turns.empty())return 2;
        for(unsigned i=0;i<legs.size();++i)total=platforms(i,legs[i],d,total);
        return total?0:1;
    }
    if(activity && (experiment!='A' || orderTest || d.motion.empty() || !d.turns.empty() || first<0 || first>=600))
        return 2;
    bool schedule=campaign==Campaign::Plan || campaign==Campaign::Field;
    if((campaign==Campaign::Bank || campaign==Campaign::Gaps || campaign==Campaign::Reference || campaign==Campaign::Regimes || campaign==Campaign::Clocks) && (experiment!='A' || orderTest || !d.turns.empty() || first<0 || first>=600))
        return 2;
    if(schedule){
        // Course proxy inputs reserve GPS samples for synthesised turns.
        // Mixing those streams into timing trials changes which searches hit.
        if(orderTest || (experiment!='A' && experiment!='P') || !d.turns.empty() || first<0 || first>=600){
            fprintf(stderr,"Use --automatic or --pinned-offset with the original phone recording.\n");
            return 2;
        }
        printf("BudgetInput %c %d %d %u %zu %zu\n",experiment,warmup,first,count,d.phone.size(),d.targets.size());
    }
    for(unsigned i=0;i<legs.size();++i){
        auto& l=legs[i];
        if(schedule){
            if(experiment!='A'){
                atlas.beginFrame();bool found=l.identify(d);end();
                if(!found){printf("Absent %u\n",i);continue;}
            }
            total+=windows(i,l,d,warmup,first,experiment!='A',campaign==Campaign::Field);continue;
        }
        if(experiment=='A'){
            assert(first>=0 && first<600);
            if(activity){
                for(unsigned mode=0;mode<std::size(MotionTrial::arms);++mode){
                    auto t=production(MotionTrial::arms[mode]);t.serviceDiagnostics=false;
                    automatic(i,l.begin,l.until,d,warmup,first,t,false,nullptr,mode);
                }
            }else if(campaign==Campaign::Gaps){
                for(auto& gap:gaps)
                    automatic(i,l.begin,l.until,d,warmup,first,gap.trial,false,gap.prior);
            }else if(campaign==Campaign::Clocks){
                for(auto& test:clocks())automatic(i,l.begin,l.until,d,warmup,first,test);
            }else if(campaign==Campaign::Regimes){
                for(auto& test:regimes())automatic(i,l.begin,l.until,d,warmup,first,test);
            }else if(campaign==Campaign::Reference){
                auto test=production("all");test.serviceDiagnostics=false;test.traceSupport=true;
                automatic(i,l.begin,l.until,d,warmup,first,test);
            }else if(campaign==Campaign::Bank){
                automatic(i,l.begin,l.until,d,warmup,first,production("all"),true);
            }else if(campaign==Campaign::Disruption || campaign==Campaign::Pace){
                for(auto test:campaign==Campaign::Pace?shared:interruptions)
                    automatic(i,l.begin,l.until,d,warmup,first,test);
            }else if(campaign!=Campaign::Standard){
                // Match the live departure clock. Both arms see the same
                // request times and the same sequence of delivered fixes.
                for(unsigned n:{2u,CardPassage::Limit})
                    automatic(i,l.begin,l.until,d,warmup,first,
                              {n==2?"all":"adaptive",{0,0},1,ridebook::departureTrial(),n,true});
                if(campaign==Campaign::Power)for(float power:{.5f,.25f})
                    automatic(i,l.begin,l.until,d,warmup,first,{power==.5f?"half":"quarter",
                              {0,0},1,ridebook::departureTrial(),CardPassage::Limit,true,power});
            }else for(auto test:searches)automatic(i,l.begin,l.until,d,warmup,first,test);
            ++total;continue;
        }
        atlas.beginFrame();bool found=l.identify(d);end();
        if(!found){printf("Absent %u\n",i);continue;}
        auto train=l.train;unsigned prior=0;
        printf("Leg %u %s %u\n",i,train.label,train.run.count);
        if(experiment=='O'){offsets(i,l,d);++total;continue;}
        if(first>0 || experiment=='L' || experiment=='V' || experiment=='R'){total+=sequence(i,l,d,warmup,first,experiment,orderTest);continue;}
        for(unsigned j=1;j<train.run.count;++j){
            atlas.beginFrame();StopName name;ridebook::DatedCall c;uint32_t id;
            assert(lookup.begin(atlas.rideFiles()) && lookup.readCall(train,int(j)-train.match.at.seq,name,c,id));
            if(c.flags&2){end();continue;}
            bool inWindow=Time(c.arrival)*1000>=l.begin && Time(c.arrival)*1000<l.until+480000;
            Trial t;bool ok=inWindow && t.init(l,prior,j,d,first==-1);prior=j;end();
            if(!inWindow)continue;
            if(!ok){printf("Skipped %u %u\n",i,j);continue;}
            ++total;evaluate(i,t,d,l.until,warmup);
        }
    }
    return total?0:1;
}
}
