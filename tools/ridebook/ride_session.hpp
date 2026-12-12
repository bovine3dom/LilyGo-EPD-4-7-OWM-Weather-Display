// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "device_schedule.hpp"
#include "station_places.hpp"
namespace ridebook {
// Keys from the most recent measured query. A partial candidate list cannot establish agreement.
struct CoastKeys {
    static constexpr unsigned Limit=TrainList::Limit;
    RunKey keys[Limit]{};int rank[Limit]{};unsigned n=0;
    void remember(const TrainList& list){
        n=0;if(list.skipped || list.total!=list.n || list.n>Limit)return;
        for(unsigned j=0;j<list.n;++j){rank[n]=list.items[j].rank;keys[n++]=list.items[j].key;}
    }
};
// A dated rider observation can start the same trajectory as a rail fix.
// The monotonic tick carries the clock through a gap, including tick rollover.
enum class Relation {Previous,Here,Next};
struct StationHint {
    RunKey key{};int line=-2;unsigned board=0,end=0,call=0;
    Relation relation=Relation::Here;
    uint32_t observed=0;int lag=0;
    int64_t utcMs=0;uint32_t at=0;
    int64_t clock(uint32_t now)const{return utcMs+int32_t(now-at);}
};
struct RideSession {
    StationHint hint;
    bool fromCall()const{return hint.utcMs && selected.run>=0 && sameRun(hint.key,selected);}
    RideMeter meter{0};StationGate gate;Evidence events;Trail trail;Service service;RunKey selected,tunnelGuess;CoastKeys coast;Position position,compared;
    uint32_t lastAt=0,startUtc=0,lastUtc=0,pendingSequence=0,searchAt=0,revision=0;
    uint64_t datedAt=0,arrivalAt=0;uint32_t arrivalStation=0;
    bool started=false,inGap=false,armedAtSplit=false,rawEpochs=false;
    StationStill stationWindow;PlaceHit place;uint32_t nearFixes=0,speedFixes=0,positionFixes=0;
    uint64_t elapsed(uint32_t now) const {return started?meter.elapsed_ms+uint32_t(now-lastAt):0;}
    RunKey reference()const{return selected.run>=0?selected:static_cast<RunKey>(service);}
    RunKey displayTrain()const{
        auto ref=reference();if(ref.run>=0)return ref;
        for(unsigned j=0;j<coast.n;++j)if(sameRun(coast.keys[j],tunnelGuess) && coast.rank[j]-coast.rank[0]<=415)return tunnelGuess;
        return service.guess; // Published suggestion; it never becomes a recorded selection.
    }
    Position freshPosition(uint32_t now)const{return !inGap && now-lastAt<=RideMeter::MaxGap?position:Position{};}
    // Keep the measured query through a tunnel, a long outage and intentional sleep.
    Position pickerPosition(uint32_t now)const{
        auto p=freshPosition(now);return p.utc?p:started?compared:Position{};
    }
    TrainList choices(const Timetable& tt,uint32_t now,TrainList::Item after={},RunKey wanted={})const{
        auto p=pickerPosition(now);return p.utc?tt.match(events,trail,p,service,after,wanted):TrainList{};
    }
    bool useTrain(const Timetable& tt,RunKey key,uint32_t now){
        if(key.run>=0 && !choices(tt,now,{},key).includes)return false;
        if(!sameRun(selected,key))++revision;
        selected=key;return true;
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
    void stopEvent(const Visit& v,bool dep,uint32_t utc){
        uint64_t at=dep?v.last_ms:v.first_ms;
        if(!utc || (!dep && (!v.arrival_seen || (arrivalStation==v.station && arrivalAt==at))) ||
           (dep && !v.departure_seen) || meter.elapsed_ms-at>StationEvidence::Settle+StationEvidence::MaxGap)return;
        uint32_t delta=(meter.elapsed_ms-at+500)/1000;
        if(utc>delta && events.add({v.station,utc-delta,dep}) && !dep){arrivalStation=v.station;arrivalAt=at;}
    }
    static const Anchor* tableAnchor(const Timetable& tt,uint32_t id,const StationPlaces* places=nullptr){
        if(id)for(unsigned i=0;i<tt.stations;++i){auto& a=tt.anchors[i];
            if((places?places->canonical(a.id):a.id)==id)return &a;}
        return nullptr;
    }
    // The field recorder supplies one raw receiver epoch. A missing Doppler speed is NAN.
    void fix(const Timetable& tt,uint32_t now,uint32_t utc,float kmh,float chain,float east,float north,float sigma,
             int direction=0,bool onLine=true,const StationPlaces* places=nullptr){
        bool measured=std::isfinite(kmh) && kmh>=0 && kmh<=500;
        bool located=std::isfinite(east) && std::isfinite(north) && sigma>=0 && sigma<=60;
        if(!measured && !(places && std::isnan(kmh) && located))return;
        if(started && (int32_t(now-lastAt)<0 || (now==lastAt && !inGap)))return;
        if(!started){if(armedAtSplit && int32_t(now-lastAt)<=0)return;
            meter=RideMeter(now);started=true;armedAtSplit=false;lastAt=now;}
        if(utc){
            uint64_t t=elapsed(now);
            if(lastUtc && std::abs(int64_t(utc)-int64_t(lastUtc)-int64_t((t-datedAt)/1000))>5){
                events={};trail={};service={};hint={};selected=tunnelGuess={};coast.n=0;position=compared={};arrivalStation=0;++revision;
            }
            if(!startUtc && utc>t/1000)startUtc=utc-t/1000;
            lastUtc=utc;datedAt=t;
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
            position={utc,chain,direction,onLine?0u:station->id};
        }
        Visit closed;meter.fix(now,kmh,place.id,&closed,places?&ev:nullptr);lastAt=now;inGap=false;
        Event prior=events.n?events.items[events.n-1]:Event{};
        // Match the timetable's own provider ID. The archived visit keeps its physical place ID.
        auto recordEvent=[&](Visit v,bool departure){if(auto a=tableAnchor(tt,v.station,places)){v.station=a->id;stopEvent(v,departure,utc);}};
        if(closed.station){recordEvent(closed,false);recordEvent(closed,true);}
        Visit open;if(meter.current_stop(open))recordEvent(open,false);
        bool moving=trail.moving(),passed=trail.sample(position,measured?kmh:0,tt.anchors,tt.stations);
        bool event=events.n && events.items[events.n-1].utc!=prior.utc;
        if((event && tt.covers(utc)) || (position.utc && (passed || !prev.utc || prev.dir!=position.dir ||
            (!moving && trail.moving()) || now-searchAt>=12000))){
            if(position.utc)compared=position;
            auto list=tt.match(events,trail,compared,service);service=list.service;coast.remember(list);searchAt=now;++revision;
        }
        if(utc && !tt.covers(utc)){service={};selected=tunnelGuess={};coast.n=0;compared={};}
        if(prev.utc && !position.utc)++revision;
        if(utc && selected.run>=0 && !tt.plan(selected).active(utc))selected={};
    }
    void changeLine(){
        // Chainage belongs to one railway. Keep the rider's meter, measured visits and trip clock.
        gate={};events={};trail={};service={};hint={};selected=tunnelGuess={};coast.n=0;position=compared={};arrivalStation=0;searchAt=0;++revision;
    }
    void pause(uint32_t now){
        stationWindow={};place={};position={};trail.interrupt();++revision;if(started){meter.gap(now);lastAt=now;inGap=true;gate={};}
    }
    void idle(uint32_t now){if(started && int32_t(now-lastAt)>0 && now-lastAt>(inGap?60000u:rawEpochs?StationEvidence::MaxGap:RideMeter::MaxGap))pause(now);}
    void wake(uint32_t now,uint64_t skipped){stationWindow={};place={};position={};trail.interrupt();++revision;armedAtSplit=false;if(started){meter.resume(now,skipped);lastAt=now;inGap=true;gate={};}}
    template<class Archive> bool split(uint32_t now,Archive archive){
        if(started && !meter.new_trip(now,archive))return false;
        *this=RideSession{};armedAtSplit=true;lastAt=now;return true;
    }
};
}
