// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "device_schedule.hpp"
#include "station_places.hpp"
#include "rail_traffic.hpp"
#include <limits>
namespace ridebook {
// Keys from the most recent measured query. A partial candidate list cannot establish agreement.
struct CoastKeys {
    static constexpr unsigned Limit=TrainList::Limit;
    RunKey keys[Limit]{};int rank[Limit]{};unsigned n=0;
    float history[Limit]{}; // Marginal log likelihood from earlier motion grids.
    DelayState fits[Limit]{};uint32_t epoch=0;
    int index(RunKey key)const{
        for(unsigned i=0;i<n;++i)if(sameRun(keys[i],key))return int(i);
        return -1;
    }
    const DelayState* fit(RunKey key,uint32_t utc)const{
        int i=index(key);return i>=0 && epoch && utc==epoch?fits+i:nullptr;
    }
    // Refresh the retained hypotheses on each measurement. The more
    // expensive search for new services can run less frequently.
    void update(const Timetable& tt,const Evidence& events,const Trail& trail,Position p){
        epoch=p.utc;
        for(unsigned i=0;i<n;++i){
            fits[i].fit(tt.plan(keys[i]),events,trail,p);
            rank[i]=fits[i].score();
        }
    }
    float logGain(RunKey key)const{
        for(unsigned i=0;i<n;++i)if(sameRun(keys[i],key))return history[i];
        return 0;
    }
    void remember(const TrainList& list){
        epoch=0;
        if(list.skipped || list.total!=list.n || list.n>Limit){n=0;return;}
        float retained[Limit];
        for(unsigned j=0;j<list.n;++j)retained[j]=logGain(list.items[j].key);
        n=list.n;
        for(unsigned j=0;j<n;++j){rank[j]=list.items[j].rank;keys[j]=list.items[j].key;history[j]=retained[j];}
    }
};
// A dated rider observation can start the same trajectory as a rail fix.
// The monotonic tick carries the clock through a gap, including tick rollover.
enum class Relation {Previous,Here,Next};
// The rider reports a rounded delay. Divide the probability equally
// either side of the button value. The lower half of 0m is exactly on
// time. Intersect the interval with the observed station relation once.
struct DelayBand {
    static constexpr unsigned Count=5;
    int lo=0,centre=0,hi=0; // whole seconds, exclusive upper limit
    float left=0;
    bool valid()const{return hi>lo;}
    static DelayBand choose(unsigned button,int first=0,int until=4500){
        constexpr int minutes[]={0,5,15,30,60,90};
        if(button>=Count)return {};
        int m=60*minutes[button],a=button?30*(minutes[button-1]+minutes[button]):0;
        int b=30*(minutes[button]+minutes[button+1]);
        int l=std::max(first,a),h=std::min(until,b);if(h<=l)return {};
        int c=std::clamp(m,l,h);
        float lower=m>a?float(c-l)/(m-a):float(l==0);
        float upper=float(h-c)/(b-m);
        return {l,c,h,lower/(lower+upper)};
    }
    int quantile(float p)const{
        if(!valid())return 0;
        float s=left==1 || p<left?lo+(centre-lo)*p/left:centre+(hi-centre)*(p-left)/(1-left);
        return std::clamp(int(lroundf(s)),lo,hi-1);
    }
    // Probability of a delay strictly below the cut. At 0m, the
    // left half of the band is an atom at the advertised departure.
    float before(int cut)const{
        if(cut<=lo)return 0;
        if(cut>=hi)return 1;
        if(cut<=centre)return left*(cut-lo)/(centre-lo);
        return left+(1-left)*(cut-centre)/(hi-centre);
    }
    float mean()const{return .5f*(centre+left*lo+(1-left)*hi);}
    float variance()const{
        float l=centre-lo,r=hi-centre;
        return (left*l*l+(1-left)*r*r)/12+left*(1-left)*(l+r)*(l+r)*.25f;
    }
};
// A boarding choice can span several dated timetables. Each entry
// identifies the next local run. The current call indices stay local.
struct Onward {
    static constexpr unsigned Limit=8;
    uint16_t run[Limit]{};
    uint8_t n=0,midnight=0,end=0;
};
struct StationHint {
    RunKey key{};int line=-2;unsigned board=0,end=0,call=0;
    Relation relation=Relation::Here;
    uint32_t observed=0;int lag=0;
    int64_t utcMs=0;uint32_t at=0;DelayBand delay;Onward onward;
    int64_t clock(uint32_t now)const{return utcMs+int32_t(now-at);}
    // A real fix at the time of the report can still locate the platform.
    // A previous or next call only identifies an interval of the route.
    bool replacesPosition(uint32_t utc)const{
        return relation==Relation::Here && utc<observed && observed-utc>3;
    }
};
// A soft observation supplies one likelihood per motion cell. The source
// applies its power and correlation model before it combines shared errors.
// Missing observations contribute the identity. Validate the entire panel
// before changing either phase. Structural zeros belong in the prior.
struct PhaseLikelihood {
    using Row=float[MotionLaw::Cells];
    Row phase[2];
    PhaseLikelihood(){for(auto& row:phase)std::fill_n(row,MotionLaw::Cells,1.f);}
    bool valid()const{
        for(auto& row:phase)for(float p:row)if(!(p>0 && std::isfinite(p)))return false;
        return true;
    }
};

// P(motion | phase, run), P(other phase | run), and the marginal
// observation likelihood for the dated run. The same panel updates all three.
class PhasePosterior {
    MotionPosterior motion[2];
    float logOdds=-INFINITY,logEvidence=0;
public:
    unsigned reports=0,views=0;
    void prior(float other){
        logOdds=other<=0?-INFINITY:other>=1?INFINITY:logf(other)-log1pf(-other);
    }
    // A change of pace redistributes progress within a phase. It supplies
    // zero new evidence about the run, route or original departure.
    bool diffuse(const PhasePosterior& prior,float step){
        bool first=motion[0].diffuse(prior.motion[0],step);
        return motion[1].diffuse(prior.motion[1],step) || first;
    }
    const MotionLaw& law(unsigned phase)const{return motion[phase];}
    bool possible(bool other)const{return std::isfinite(logOdds) || other==(logOdds>0);}
    bool preferOther()const{return logOdds>0;}
    float probability(bool other)const{
        // Keep scoring a phase even after its displayed mass rounds away.
        // This floor applies only to projection. The stored odds stay intact.
        if(!std::isfinite(logOdds))return other==preferOther();
        float x=std::max(std::numeric_limits<float>::min(),expf(-fabsf(logOdds)));
        return (other==preferOther()?1.f:x)/(1+x);
    }
    float logGain()const{return logEvidence;}
    float condition(const PhaseLikelihood& observation){
        if(!observation.valid())return 1;
        float main=possible(false)?motion[0].condition(observation.phase[0]):1;
        float alt=possible(true)?motion[1].condition(observation.phase[1]):1;
        float evidence=main;
        if(main!=alt){
            evidence=probability(false)*main+probability(true)*alt;
            logOdds+=logf(alt)-logf(main);
        }
        logEvidence+=logf(evidence);
        return evidence;
    }
};
// Per trajectory, the probability of carriage shielding given its RF
// history. The final slot is a neutral route with unknown cover.
struct ReceptionLaw {
    float shielded[MotionLaw::Cells+1]{};
};
struct RunTiming:PhasePosterior {
    ReceptionLaw reception[2];
    RunKey key;
    uint32_t lastRf=0,lastContrast=0;
    bool observed=false,constrained=false;
    // A common likelihood still scores the run and its receiver state.
    // Only a difference between possible positions or departure phases
    // constrains progress on this run. Keep that time across flat reports.
    float conditionAt(const PhaseLikelihood& panel,uint32_t at){
        if(!panel.valid())return 1;
        if(!constrained || int32_t(at-lastContrast)>0){
            float reference=panel.phase[preferOther()][0];
            for(unsigned k=0;k<2;++k)if(possible(k)){
                const auto& row=panel.phase[k];
                if(std::any_of(row,row+MotionLaw::Cells,[&](float p){return p!=reference;})){
                    lastContrast=at;constrained=true;break;
                }
            }
        }
        return condition(panel);
    }
    bool constrainedAfter(uint32_t at)const{
        return constrained && int32_t(lastContrast-at)>0;
    }
};
// Reception from the same carriage and adjacent terrain is correlated.
struct ViewHistory {
    float chain=0;uint32_t at=0;
    unsigned panels=0;
    float weight(uint32_t now,float s,const ViewNoise& noise={})const{
        if(!panels)return 1;
        if(int32_t(now-at)<=0)return 0;
        return -expm1f(-float(now-at)/(1000*noise.correlationS)-fabsf(s-chain)/noise.correlationM);
    }
};
struct JointTiming {
    ViewHistory views;
    RunTiming runs[CoastKeys::Limit+1]{};unsigned n=0;uint32_t at=0,fix=0;
    RunTiming* get(RunKey key,float prior){
        for(unsigned j=0;j<n;++j)if(sameRun(key,runs[j].key))return &runs[j];
        if(n==CoastKeys::Limit+1)return nullptr;
        if(!n)views={};
        auto& r=runs[n++];r={};r.key=key;r.prior(prior);return &r;
    }
    const RunTiming* find(RunKey key)const{
        for(unsigned j=0;j<n;++j)if(sameRun(key,runs[j].key))return &runs[j];
        return nullptr;
    }
};
// A sustained measured speed is evidence about what this train can
// do on a later fast section. Both Doppler endpoints and the intervening
// distance must support it. An isolated speed spike contributes nothing.
struct ServicePace {
    RunKey key{};
    uint32_t at=0;
    float speed=0,chain=NAN;
    void observe(RunKey train,const Trail& trail,Position p){
        if(!sameRun(key,train))*this={};
        auto old=paceOrigin(trail,p);
        if(!old.utc || !(p.mps>0 && old.mps>0))return;
        float v=(p.chain-old.chain)*p.dir/(p.utc-old.utc);
        float supported=std::min({v,p.mps,old.mps});
        if(supported>=speed && supported>0 && supported<=TrainRates::Top)
            *this={train,p.utc,supported,p.chain};
    }
};
struct RideSession {
    JointTiming joint;ServicePace running;TrafficHistory traffic;
    StationHint hint;
    bool fromCall()const{return hint.utcMs && selected.run>=0 && sameRun(hint.key,selected);}
    RideMeter meter{0};StationGate gate;Evidence events;Trail trail;Service service;RunKey selected;CoastKeys coast;Position position,compared;
    uint32_t lastAt=0,startUtc=0,lastUtc=0,pendingSequence=0,searchAt=0,revision=0;
    uint64_t datedAt=0,arrivalAt=0;uint32_t arrivalStation=0;
    bool started=false,inGap=false,armedAtSplit=false,rawEpochs=false;
    StationStill stationWindow;PlaceHit place;uint32_t nearFixes=0,speedFixes=0,positionFixes=0;
    uint64_t elapsed(uint32_t now) const {return started?meter.elapsed_ms+uint32_t(now-lastAt):0;}
    RunKey reference()const{return selected.run>=0?selected:static_cast<RunKey>(service);}
    // The rider identifies a dated run, not a point on it. Keep the
    // conditional progress of that run, including any radio observations.
    void pin(RunKey key,StationHint call={}){
        if(!sameRun(key,running.key))running={};
        selected=key;hint=call;++revision;
        service={};static_cast<RunKey&>(service)=key;service.candidates=1;
        float gain=coast.logGain(key);
        if(auto fit=coast.fit(key,coast.epoch);fit && !call.observed)coast.fits[0]=*fit;
        else coast.epoch=0;
        coast.n=1;coast.keys[0]=key;coast.rank[0]=0;coast.history[0]=gain;
        auto p=joint.find(key);
        if(p && !call.observed && !call.utcMs){joint.runs[0]=*p;joint.n=1;}
        else joint.n=0;
    }
    bool bound()const{return selected.run>=0 || (service.confirmed && service.run>=0);}
    int ranked(RunKey key,int raw)const{
        if(selected.run>=0)return sameRun(key,selected)?0:INT32_MAX;
        if(int i=coast.index(key);i>=0 && coast.epoch)raw=coast.rank[i];
        if(coast.n!=service.candidates || raw==INT32_MAX)return raw;
        auto p=joint.find(key);
        // Keep sub-rank evidence across fixes. Round only for the timetable rank.
        return raw-int(lroundf(600.f*(coast.logGain(key)+(p?p->logGain():0))));
    }
    RunKey suggestion()const{
        if(selected.run>=0)return selected;
        if(!coast.n || coast.n!=service.candidates)return service.guess;
        RunKey best;int score=INT32_MAX;
        for(unsigned j=0;j<coast.n;++j){
            int r=ranked(coast.keys[j],coast.rank[j]);
            if(r<score){score=r;best=coast.keys[j];}else if(r==score)best={};
        }
        return best;
    }
    RunKey displayTrain()const{
        auto ref=reference();return ref.run>=0?ref:suggestion();
    }
    Position freshPosition(uint32_t now)const{return !inGap && now-lastAt<=RideMeter::MaxGap?position:Position{};}
    // Keep the measured query through a tunnel, a long outage and intentional sleep.
    Position pickerPosition(uint32_t now)const{
        auto p=freshPosition(now);return p.utc?p:started?compared:Position{};
    }
    TrainList choices(const Timetable& tt,uint32_t now,TrainList::Item after={},RunKey wanted={})const{
        if(selected.run>=0){
            TrainList list;auto q=tt.plan(selected);if(!q.n)return list;
            list.service=service;list.includes=sameRun(wanted,selected);
            list.offer({selected,q.stop(q.n-1).id,0},after);
            return list;
        }
        auto p=pickerPosition(now);if(!p.utc)return {};
        if(coast.n && coast.n==service.candidates && coast.epoch==p.utc){
            TrainList list;list.service=service;list.service.guess=suggestion();
            for(unsigned i=0;i<coast.n;++i){
                auto key=coast.keys[i];auto q=tt.plan(key);auto x=q.at(p);
                int16_t minutes=x.phase==Phase::Between?int16_t(std::lround(x.seconds/60.f)):int16_t(INT16_MIN);
                list.offer({key,q.stop(q.n-1).id,ranked(key,coast.rank[i]),minutes},after);
                list.includes|=sameRun(key,wanted);
            }
            return list;
        }
        auto list=tt.match(events,trail,p,service,after,wanted);
        if(list.total==coast.n && list.n==list.total){
            for(unsigned j=0;j<list.n;++j){auto& item=list.items[j];item.rank=ranked(item.key,item.rank);}
            std::sort(list.items,list.items+list.n,TrainList::before);list.service.guess=suggestion();
        }
        return list;
    }
    bool useTrain(const Timetable& tt,RunKey key,uint32_t now){
        if(sameRun(selected,key))return true;
        auto p=pickerPosition(now);
        if(selected.run<0 && key.run>=0 && coast.fit(key,p.utc)){pin(key);return true;}
        // Validate an explicit replacement against the observations. The
        // previous selection supplies no evidence for automatic matching.
        auto list=tt.match(events,trail,p,selected.run>=0?Service{}:service,{},key);
        if(key.run>=0){
            if(!p.utc || !list.includes)return false;
            pin(key);
        }else{
            if(fromCall())joint.n=0;
            selected={};hint={};++revision;
            service=list.service;coast.remember(list);compared=p;searchAt=now;
            if(p.utc)coast.update(tt,events,trail,p);
        }
        return true;
    }
    bool hasRange(uint32_t now)const{
        auto p=freshPosition(now);return selected.run<0 && service.candidates>1 && service.estimateAt &&
            p.utc>=service.estimateAt && p.utc-service.estimateAt<=12 && !p.stationOnly;
    }
    int lastTimedCall(const RunPlan& plan,Event& event)const{
        for(unsigned j=events.n;j>0;--j){auto e=events.items[j-1];int k=plan.eventCall(e);
            if(k>=0){event=e;return k;}}
        return -1;
    }
    bool lastComparison(const Timetable& tt,Event& event,int& seconds)const{
        if(!events.n)return false;
        return comparisonFor(tt.plan(reference()),event,seconds);
    }
    bool comparisonFor(const RunPlan& plan,Event& event,int& seconds)const{
        int k=lastTimedCall(plan,event);if(k<0)return false;
        seconds=int(int64_t(event.utc)-(event.departure?plan.dep(k):plan.arr(k)));return true;
    }
    Passage progress(const Timetable& tt,uint32_t now)const{
        auto p=freshPosition(now);if(!tt.covers(p.utc))return {};
        auto plan=tt.plan(reference());int first=selected.run<0?service.call:-1;
        if(events.n){auto e=events.items[events.n-1];if(p.utc<e.utc)return {};
            if(selected.run>=0)first=lastTimedCall(plan,e);}
        return plan.at(p,unsigned(std::max(0,first)));
    }
    bool approached(const Anchor& stop,uint32_t utc)const{
        // The meter also detects movement on foot. Look for an earlier
        // departure at another stop or an inbound, moving rail checkpoint
        // outside the platform. Stationary fixes alone cannot date a train.
        for(unsigned j=0;j<events.n;++j){
            auto e=events.items[j];
            if(!e.presenceOnly && e.station!=stop.id && e.utc<utc)return true;
        }
        for(unsigned j=0;j<trail.n;++j){
            auto p=trail.points[j];
            if(p.utc<utc && (stop.chain-p.chain)*p.dir>315)return true;
        }
        return false;
    }
    void stopEvent(const Visit& v,bool dep,uint32_t utc,const Anchor& stop){
        uint64_t at=dep?v.last_ms:v.first_ms;
        if(!utc || (!dep && (!v.arrival_seen || (arrivalStation==v.station && arrivalAt==at))) ||
           (dep && !v.departure_seen) || meter.elapsed_ms-at>StationEvidence::Settle+StationEvidence::MaxGap)return;
        uint32_t delta=(meter.elapsed_ms-at+500)/1000;
        if(utc<=delta)return;
        auto t=utc-delta;
        if(events.add({v.station,t,dep,!dep && !approached(stop,t)}) && !dep){arrivalStation=v.station;arrivalAt=at;}
    }
    static const Anchor* tableAnchor(const Timetable& tt,uint32_t id,const StationPlaces* places=nullptr){
        if(id)for(unsigned i=0;i<tt.stations;++i){auto& a=tt.anchors[i];
            if((places?places->canonical(a.id):a.id)==id)return &a;}
        return nullptr;
    }
    // The field recorder supplies one raw receiver epoch. A missing Doppler speed is NAN.
    void fix(const Timetable& tt,uint32_t now,uint32_t utc,float kmh,float chain,float east,float north,float sigma,
             int direction=0,bool onLine=true,const StationPlaces* places=nullptr,float coarse=0){
        bool measured=std::isfinite(kmh) && kmh>=0 && kmh<=500;
        bool located=std::isfinite(east) && std::isfinite(north) && sigma>=0 && std::isfinite(sigma);
        if(!measured && !(places && std::isnan(kmh) && located))return;
        if(started && (int32_t(now-lastAt)<0 || (now==lastAt && !inGap)))return;
        if(!started){if(armedAtSplit && int32_t(now-lastAt)<=0)return;
            meter=RideMeter(now);started=true;armedAtSplit=false;lastAt=now;}
        if(utc){
            uint64_t t=elapsed(now);
            if(lastUtc && std::abs(int64_t(utc)-int64_t(lastUtc)-int64_t((t-datedAt)/1000))>5){
                events={};trail={};running={};traffic={};joint.n=0;position=compared={};arrivalStation=0;++revision;
                if(selected.run<0){service={};coast.n=0;}
            }
            if(!startUtc && utc>t/1000)startUtc=utc-t/1000;
            lastUtc=utc;datedAt=t;
            if(measured)traffic.observe(utc,kmh/3.6f,east,north,sigma);
        }
        uint32_t dt=now-lastAt;
        if(dt>RideMeter::MaxGap){gate={};position={};trail.interrupt();}
        if(dt>StationEvidence::MaxGap){stationWindow={};place={};}
        rawEpochs=places!=nullptr;
        bool slow=!measured || kmh<=7.2f;
        if(places && places->points())place=slow?places->locate(east,north,sigma,place.id):PlaceHit{};
        else place={gate.locate(tt.anchors,tt.stations,slow && chain>=0?chain:NAN,east,north,sigma),-1,false};
        if(measured)++speedFixes;else ++positionFixes;
        if(place.id)++nearFixes;
        auto ev=stationWindow.observe(now,place.id,east,north,sigma,kmh);
        auto station=tableAnchor(tt,place.id,places);
        // A wide platform match can offer services there. Running progress still needs a close rail fix.
        auto prev=position;position={};
        if(places && station && (!measured || !onLine || chain<0)){
            chain=station->chain;onLine=false;direction=0;
        }
        if(tt.covers(utc) && (measured || (ev.settled && station)) && std::isfinite(chain) && chain>=0 &&
           located && (onLine || station) && (!prev.utc || std::fabs(chain-prev.chain)<=120.f+dt*.1f)){
            if(!direction && !station && slow)direction=prev.dir;
            position={utc,chain,direction,onLine?0u:station->id,std::max(sigma,coarse),measured?kmh/3.6f:NAN};
        }
        if(position.utc && joint.n){
            // A new rail measurement locates us again. Marginalise the old
            // progress into the identity of each surviving train exactly once.
            for(unsigned j=0;j<coast.n;++j)if(auto p=joint.find(coast.keys[j]))coast.history[j]+=p->logGain();
            joint.n=0;++revision;
        }
        Visit closed;meter.fix(now,kmh,place.id,&closed,places?&ev:nullptr);lastAt=now;inGap=false;
        Event prior=events.n?events.items[events.n-1]:Event{};
        // Match the timetable's own provider ID. The archived visit keeps its physical place ID.
        auto recordEvent=[&](Visit v,bool departure){if(auto a=tableAnchor(tt,v.station,places)){v.station=a->id;stopEvent(v,departure,utc,*a);}};
        if(closed.station){recordEvent(closed,false);recordEvent(closed,true);}
        Visit open;if(meter.current_stop(open))recordEvent(open,false);
        // A broad fix can rank and locate trains. Only close crossings can prove a skipped call.
        bool moving=trail.moving(),passed=trail.sample(coarse>0?Position{}:position,measured?kmh:0,tt.anchors,tt.stations);
        bool event=events.n && events.items[events.n-1].utc!=prior.utc;
        if((event && tt.covers(utc)) || (position.utc && (passed || !prev.utc || prev.dir!=position.dir ||
            (!moving && trail.moving()) || now-searchAt>=12000))){
            if(position.utc)compared=position;
            if(selected.run<0){
                auto list=tt.match(events,trail,compared,service);service=list.service;coast.remember(list);
            }
            searchAt=now;++revision;
        }
        if(position.utc){
            compared=position;
            if(selected.run>=0)coast.epoch=0;
            else if(coast.n){
                coast.update(tt,events,trail,position);
                if(service.run<0)service.guess=suggestion();
            }
        }
        if(bound() && position.utc && !coarse)running.observe(reference(),trail,position);
        if(utc && !tt.covers(utc) && selected.run<0){service={};joint.n=coast.n=0;compared={};}
        if(prev.utc && !position.utc)++revision;
    }
    void changeLine(){
        // Chainage belongs to one railway. Keep the rider's meter, measured visits and trip clock.
        gate={};events={};trail={};running={};traffic={};service={};hint={};selected={};joint.n=coast.n=0;position=compared={};arrivalStation=0;searchAt=0;++revision;
    }
    void continueOn(RunKey next,StationHint call={}){
        auto pace=running;
        bool carry=pace.at && sameRun(pace.key,selected);
        changeLine();pin(next,call);
        if(carry){running=pace;running.key=next;running.chain=NAN;}
    }
    void connection(uint32_t now,uint32_t utc){
        if(!started){
            meter=RideMeter(now);started=true;armedAtSplit=false;lastAt=now;startUtc=utc;
        }
        meter.markConnection();pause(now);changeLine();
    }
    void pause(uint32_t now){
        stationWindow={};place={};position={};trail.interrupt();++revision;if(started){meter.gap(now);lastAt=now;inGap=true;gate={};}
    }
    void idle(uint32_t now){if(started && int32_t(now-lastAt)>0 && now-lastAt>(inGap?60000u:rawEpochs?StationEvidence::MaxGap:RideMeter::MaxGap))pause(now);}
    void wake(uint32_t now,uint64_t skipped){
        stationWindow={};place={};position={};trail.interrupt();++revision;armedAtSplit=false;if(started){meter.resume(now,skipped);lastAt=now;inGap=true;gate={};}}
    template<class Archive> bool split(uint32_t now,Archive archive){
        if(started && !meter.new_trip(now,archive))return false;
        *this=RideSession{};armedAtSplit=true;lastAt=now;return true;
    }
};
}
