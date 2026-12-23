// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_times.h"
#include "card_provider.h"
#include "card_ranges.h"
#include "card_turn.h"
#include "phone_rolling.h"
#include "connection.h"
#include "card_motion.h"
#include "card_boarding.h"
#include "trip_screens.h"
#include "trip_strip.h"
#include "world_zones.h"

namespace badge::card {
// Work only on measured, coalesced receiver epochs. The panel and the picker use the last
// complete result, including during GPS gaps. A prediction never becomes a station visit.
class CardJourney {
    friend class CallSheet;
    friend class RecordedChoice;
    static constexpr unsigned Slots=80*rail_limits::history;
    sd::ReceiverEpoch pending[Slots];unsigned head=0,count=0;
    sd::StationRide ride;
    sd::Observation presence{};
    RideLookup search;
    TrainPage staging;
    CardTrain automatic;
    char edition[65]{};
    bool retry=false,more=false,loadLeg=false;
    uint32_t legAt=0;
    phone::RollingHistory rolling;
    ridebook::RollingTrace motion;
    // A pick can come after the receiver went dark. Replay the original
    // measurements with their original ticks, including the boarding stop.
    sd::ReceiverEpoch recent[Slots];
    unsigned first=0,kept=0;
    MovingSearch moving;
    const ridebook::RouteWeight::Stump* correction=nullptr;
    unsigned trees=0;
    int64_t attempted=0;
    bool courseOnly=false,resumeSearch=false;
    bool midRide(RideFiles f){
        resumeSearch=false;
        if(!kept || ride.size() || manual || !f.refs || !f.refs->motion[0].bytes)return false;
        auto& b=recent[(first+kept-1)%Slots];
        bool cooling=attempted && b.utc-attempted<(page.n?120:60);
        if(cooling && !courseOnly)return false;
        // Check elapsed time and displacement, independent of sample count.
        // An isolated Assist epoch can instead supply measured course and speed.
        const sd::ReceiverEpoch* prior=nullptr;
        for(unsigned k=2;k<=kept;++k){
            auto& a=recent[(first+kept-k)%Slots];
            if(MovingSearch::usable(a,b)){prior=&a;break;}
        }
        if(!prior && !MovingSearch::directed(b))return false;
        // A sustained baseline can promptly replace a one-fix proposal.
        if(cooling && !prior)return false;
        if(attempted && !courseOnly && page.total==1 && passage.ready() && passage.active().anchor.fix.utc==b.utc)return false;
        // Compress a burst to one platform observation. A prior search
        // already includes the older epochs in its continuation weight.
        const sd::ReceiverEpoch* start=nullptr;
        if(moving.discovery.boardingOdds>0){
            float best=0;
            for(unsigned k=2;k<=kept;++k){
                auto& a=recent[(first+kept-k)%Slots];
                if(prior && a.stamp()>=prior->stamp())continue;
                float odds=moving.boardingOdds(a,b);
                if(odds>best){best=odds;start=&a;}
            }
        }
        auto oldAttempt=attempted;bool oldCourse=courseOnly;
        attempted=b.utc;courseOnly=!prior;
        auto log=passage.audit;
        if(log)log->begin(RouteAudit::Moving,RouteAudit::Stamp::fix(b));
        bool opened=search.begin(f);
        bool found=opened && moving.find(search,f,b,prior,{},start,log);
        if(!found || f.interrupted() || !moving.page(search,0,staging,true)){
            if(f.interrupted()){
                // remember() already committed the measurement. Retry only
                // discovery, without replaying it into the current posterior.
                attempted=oldAttempt;courseOnly=oldCourse;resumeSearch=true;
            }
            if(log)log->finish(page,passage,resumeSearch?RouteAudit::Interrupted:!opened?RouteAudit::SearchRead:found?RouteAudit::DetailRead:
                moving.scanned?RouteAudit::NoMatch:RouteAudit::MotionRead,opened?moving.overflowOffers:0);
            staging=page;return false;
        }
        choice=staging.trains[0];error=false;publish();
        float gain=0;
        if(trees && page.n>=2 && !TrainPage::sharedWindow(page.trains[0],page.trains[page.secondWindow()]))
            gain=ridebook::RouteWeight::correction(page.pairFeatures(b,page.secondWindow()),correction,trees);
        prepareLeg(f,true,nullptr,gain);condition(b.ms);
        if(log)log->finish(page,passage,RouteAudit::Ok,moving.overflowOffers);
        return true;
    }
    void remember(sd::ReceiverEpoch r){
        if(!r.utc)return;
        if(kept==Slots){first=(first+1)%Slots;--kept;}
        // Keep the search endpoints and later route replay in measurement
        // order. The current passage has its own live posterior to condition.
        unsigned i=kept++;
        while(i && recent[(first+i-1)%Slots].stamp()>r.stamp()){
            recent[(first+i)%Slots]=recent[(first+i-1)%Slots];--i;
        }
        recent[(first+i)%Slots]=r;
        passage.observe(r);providers.condition(passage);refreshWinner();
    }
    void prepareLeg(RideFiles files,bool opened=false,const ridebook::StationHint* start=nullptr,float gain=0){
        loadLeg=false;
        if(manual && page.status!=sd::Status::Ok)return;
        bool bootstrap=false;
        unsigned before=passage.branches(),generation=passage.generation();
        if(!manual && page.total>1 && page.skipped)return;
        // The first complete set can replace the graph. Never expose a
        // partly built set of clocks, or interrupt its in-place commit.
        phase=passage.ready()?Replacing:Starting;
        if(!manual && page.total>1)bootstrap=passage.prepareCandidates(files,search,page,opened,gain);
        else passage.prepare(files,search,choice,page.table==choice.source && page.status==sd::Status::Ok && page.total==1,opened);
        phase=Idle;
        if(!passage.ready())return;
        if(start)passage.seed(*start);
        if(bootstrap && before && generation==passage.generation() && passage.branches()>before){
            int64_t previous[2]{};
            for(unsigned j=0;j<kept;++j)passage.extend(before,recent[(first+j)%Slots],previous);
        }else for(unsigned j=0;j<kept;++j)passage.observe(recent[(first+j)%Slots],bootstrap);
        providers.condition(passage);
        // Only new clocks need the buffered intervals. A list refresh or
        // a wider search preserves the posterior on each retained clock.
        unsigned fresh=generation==passage.generation()?before:0;
        if(fresh<passage.branches())motion.prepare(!fresh);
        refreshWinner();
    }
    uint32_t retryAt=0;
    int64_t stretch=0;
    uint64_t beforeStretch=0;
    // Keep measured dwell independent of the scheduled calls. A fix gap can split one visit.
    void measure(bool changed,const NearbyStop& station){
        if(!ride.size())return;
        auto& event=ride.observations()[ride.size()-1];bool departure=event.event==sd::Event::Departure;
        if(changed && !departure){
            auto name=*station.name?station.name:page.n?choice.here.name:"Station stop";
            // Keep the endpoints even after the visible dwell list fills.
            // The observation time can precede confirmation by several fixes.
            if(kept && (*station.name || (page.n && (manual || page.total==1)))){
                auto& at=recent[(first+kept-1)%Slots];auto& to=stops.measured.to;
                std::snprintf(to.name,sizeof(to.name),"%.39s",name);
                to.lat=event.lat;to.lon=event.lon;to.utc=event.utc;
                to.tick=at.ms-uint32_t(at.utc-event.utc)*1000u;to.source=history::Station::Measured;
                if(!stops.measured.from.valid())stops.measured.from=to;
            }
            if(stops.n==stops.Slots){++stops.excess;return;}
            unsigned at=stops.n++;
            std::snprintf(stops.names[at],sizeof(stops.names[at]),"%.39s",name);
            stops.visits[at]={0,0,0,event.event==sd::Event::Arrival,false};
            observed[at]={};
            if(page.n && page.status==sd::Status::Ok && (manual || page.total==1)){
                auto& o=observed[at];o.key=choice.key();o.seq=choice.match.at.seq;
                if(stops.visits[at].arrival_seen)o.times.arrival=event.utc;
            }
            stretch=event.utc;beforeStretch=0;
        }
        if(!stops.n || stops.excess)return;
        auto& visit=stops.visits[stops.n-1];
        int64_t first,last;
        if(ride.standing(first,last)){
            if(stretch!=first){
                stretch=first;beforeStretch=visit.observed_ms();visit.arrival_seen=false;
            }
        }else if(changed && departure){last=event.utc;visit.departure_seen=true;
            auto& o=observed[stops.n-1];
            if(page.n && page.status==sd::Status::Ok && (manual || page.total==1) && (o.key.run<0 ||
               (ridebook::sameRun(o.key,choice.key()) && o.seq==choice.match.at.seq))){
                o.key=choice.key();o.seq=choice.match.at.seq;o.times.departure=last;
            }
        }
        else return;
        if(last>=stretch)visit.last_ms=beforeStretch+1000*(last-stretch);
    }
    void publish(){
        page=staging;list={};
        if(manual){
            if(choice.moving && page.status==sd::Status::Ok)page.table=choice.source;
            page.n=page.total=1;page.skipped=0;page.trains[0]=choice;
            list.service.candidates=list.total=list.n=1;
            static_cast<ridebook::RunKey&>(list.service)=key(choice);
            list.items[0]={key(choice),0,0,page.status==sd::Status::Ok?choice.estimate():int16_t(INT16_MIN)};
            ++revision;return;
        }
        list.service.candidates=list.total=page.total;list.skipped=page.skipped;
        for(unsigned i=0;i<page.n;++i){
            auto& t=page.trains[i];
            list.items[list.n++]={key(t),0,t.match.score,t.estimate()};
        }
        if(!page.skipped)automatic=page.n?page.trains[0]:CardTrain{};
        if(page.n)list.service.guess=key(automatic);
        ++revision;
    }
    static ridebook::RunKey key(const CardTrain& t){return t.key();}
    static uint32_t local(const StopName& stop,const WorldZones& zones,bool& utc){
        int zone=stop.mapped()?zones.locate(stop.lat*.00001,stop.lon*.00001):-1;
        int shift=zones.offset(zone,stop.utc);utc=shift==WorldZones::Unknown;
        return uint32_t((stop.utc+(utc?0:60*shift))%86400);
    }
public:
    enum Phase {Idle,Scanning,Starting,Replacing};
    Phase phase=Idle;
    CardPassage passage;
    Connection connection;
    ProviderBank providers;
    RangeBank ranges;
    bool rollGraph(Network& net)const{return net.roll(motion);}
    bool motionPending()const{return !connection.active && passage.ready() && motion.pending();}
    bool resumeMotion(){
        if(!motionPending())return false;
        bool applied=motion.resume(passage.branches(),[&](uint32_t end,uint32_t request,float score,unsigned first){
            CardTurn filter;
            return filter.rolling(passage,{end-ridebook::RollingTrace::Step,end},score,{},request,first)==CardTurn::Applied;
        });
        if(applied)refreshWinner();
        return applied;
    }
    uint16_t roll(const phone::RollingBatch& batch,Network* net){
        // The phone clock tests overlap across packets. Adjacent packets
        // can have different transmission times on the badge clock.
        static_assert(phone::RollingBatch::Step==ridebook::RollingTrace::Step);
        CardTurn filter;
        return rolling.each(batch,[&](uint32_t start,uint32_t end,float score){
            if(connection.active || !currentLeg(start))return false;
            motion.add(end,batch.request,score,passage.branches());
            if(!passage.ready())return !manual && net && rollGraph(*net);
            if(filter.rolling(passage,{start,end},score,{},batch.request)!=CardTurn::Applied)return false;
            refreshWinner();return true;
        });
    }
    bool useRange(){
        if(!ranges.condition(passage,connection,manual))return false;
        refreshWinner();return true;
    }
    bool currentLeg(uint32_t tick)const{return !stops.transferred || int32_t(tick-legAt)>=0;}
    void changeMode(uint32_t now){
        connection.toggle(now);
        legAt=now;stops.transferred=true;
        ride.reset();first=kept=0;clearService();
    }
    ProjectedCalls times;
    struct ObservedCall {ridebook::RunKey key;unsigned seq=0;ridebook::CallTimes times;};
    ObservedCall observed[MeasuredStops::Slots];
    ridebook::CallTimes measured(ridebook::RunKey key,unsigned seq)const{
        for(unsigned j=stops.n;j>0;--j){auto& o=observed[j-1];
            if(o.seq==seq && ridebook::sameRun(o.key,key))return o.times;}
        return {};
    }
    bool hasCalls()const{return page.n && page.status==sd::Status::Ok && choice.run.count>=2;}
    ridebook::RailRadio radio,phoneRadio;
    MeasuredStops stops;
    TrainPage page;
    CardTrain choice;
    ridebook::TrainList list;
    bool manual=false,error=false;
    unsigned revision=0;
    // Keep the rider's row numbers stable. The displayed favourite can
    // change on any observation, including a radio-only observation.
    void refreshWinner(){
        if(manual || !passage.ready() || page.total<=1)return;
        auto& winner=passage.leader();
        if(ridebook::sameRun(key(choice),key(winner)))return;
        choice=winner;list.service.guess=key(choice);++revision;
    }
    void condition(uint32_t now){passage.condition(radio,now);refreshWinner();}
    unsigned visits()const{return ride.size();}
#if defined(H752_SEARCH_BENCH) || defined(H752_READ_TRACE)
    uint32_t candidateHash()const{return moving.fingerprint();}
#endif
    void discoveryNoise(ridebook::DiscoveryNoise model){moving.discovery=model;}
    // The optional, immutable coefficient table must outlive the journey.
    void routeWeight(const ridebook::RouteWeight::Stump* model,unsigned n){correction=model;trees=n;}
    static constexpr unsigned ChangeRow=1,FirstTrain=2;
    unsigned rows()const{return list.rows(true);}
    bool hasWork(bool picking=false)const{return count || more || loadLeg || (resumeSearch && !picking);}
    bool changingPage()const{return more;}
    void cancelPage(){more=false;error=true;++revision;}
    ridebook::RunKey pinned()const{return manual?key(choice):ridebook::RunKey{};}
private:
    void clearService(){
        if(passage.audit)passage.audit->newLeg();
        attempted=0;courseOnly=false;moving.reset();presence={};
        head=count=0;resumeSearch=loadLeg=retry=manual=error=false;more=ride.size()!=0;
        radio.clear();phoneRadio.clear();providers.clear();ranges.clear();motion.clear();
        passage.clear();choice={};staging={};publish();
    }
    void changeTrains(uint32_t now){
        // The graph tracker, GPS recorder and whole-trip meter keep running.
        // Only the current measured stand can also describe the new service.
        legAt=now;stops.transferred=true;
        int64_t start,last;
        if(ride.changeTrains(start,last)){
            while(kept && recent[first].utc<start){first=(first+1)%Slots;--kept;}
            while(kept && recent[(first+kept-1)%Slots].utc>last)--kept;
        }else first=kept=0;
        clearService();
    }
    // A cached phone fix can arrive on the next train. The network already
    // received it at its measurement time, before this service-specific queue.
    bool previousLeg(const sd::ReceiverEpoch& obs)const{
        return !currentLeg(obs.ms);
    }
public:
    void reset(){
        rolling={};connection={};edition[0]=0;first=kept=stops.n=stops.excess=0;stops.transferred=false;stops.measured={};
        stretch=beforeStretch=0;ride.reset();clearService();
    }
    void bind(const char* id){
        if(id && strcmp(id,edition)){
            // Run ordinals belong to one file. Keep measured stops and look them up again.
            attempted=0;courseOnly=false;moving.reset();
            for(auto& o:observed)o={};
            memcpy(edition,id,65);resumeSearch=loadLeg=more=error=retry=false;passage.clear();staging={};
            if(manual)staging.table=UINT32_MAX;
            else{choice={};more=ride.size()!=0;}
            publish();
        }
    }
    bool board(BoardDirectory& d,RideFiles files,unsigned from,uint32_t utc,ridebook::Relation r,unsigned button){
        return d.scan(search,files,from,utc,r,button);
    }
private:
    bool pin(RideFiles files,const CardTrain& t,uint32_t now,const ridebook::StationHint* hint){
        if(connection.active)changeMode(now);
        passage.clear();choice=t;manual=true;resumeSearch=loadLeg=retry=more=error=false;
        staging={};staging.table=t.source;staging.status=sd::Status::Ok;
        if(passage.audit)passage.audit->begin(RouteAudit::Pin,{now,hint?uint32_t(hint->observed):0});
        publish();prepareLeg(files,true,hint);
        condition(now);
        if(passage.audit)passage.audit->finish(page,passage);
        return true;
    }
public:
    bool fromStation(RideFiles files,const BoardPick& p,int64_t utcMs,uint32_t now){
        CardTrain t;
        if(!p.observed || !p.delay.valid() || !utcMs || !search.begin(files) || !search.board(p.source,p.hit,t))return false;
        ridebook::StationHint h;
        h.relation=p.relation;h.call=p.call;h.delay=p.delay;h.observed=p.observed;h.utcMs=utcMs;h.at=now;
        return pin(files,t,now,&h);
    }
    void gap(){ride.gap();radio.interrupt();phoneRadio.interrupt();}
    // Before the first card lookup, the flash station index can admit a real platform
    // observation. Retain the same dwell and departure evidence for the first SD query.
    bool buffering()const{return !*edition && !count;}
    void field(sd::ReceiverEpoch obs,const ridebook::Timetable& timetable,uint32_t place){
        if(previousLeg(obs))return;
        remember(obs);
        bool changed=ride.measured(obs,[&](const sd::Observation&){return place!=0;});
        NearbyStop station;
        if(changed && place)std::snprintf(station.name,sizeof(station.name),"%.31s",timetable.name(place));
        if(!changed)ride.refreshBoarding();
        measure(changed,station);
    }
    void add(sd::ReceiverEpoch obs){
        if(connection.active || previousLeg(obs))return;
        if(obs.phone)ranges.solution(obs.stamp());
        if(count==Slots){head=(head+1)%Slots;--count;ride.gap();}
        pending[(head+count++)%Slots]=obs;
    }
    // The caller supplies one short, exclusive read session. A failed transfer keeps the previous
    // published page and pending epoch together. Hold the ranking steady while the rider reads it.
    bool tick(uint32_t now,RideFiles files,bool picking=false,const Network* network=nullptr){
        if(!hasWork(picking) || (retry && int32_t(now-retryAt)<0))return false;
        auto log=passage.audit;
        if(loadLeg && !more){
            if(log)log->begin(RouteAudit::Select,{now});
            prepareLeg(files);condition(now);
            if(log)log->finish(page,passage);
        }
        struct Restore {Phase& p;~Restore(){p=Idle;}} restore{phase};
        phase=Scanning;
        if(resumeSearch && !picking && !more)return midRide(files);
        if(!count && !more)return false;
        if(!more && network){
            auto& r=pending[head];
            r.networkM=network->residual(r.stamp(),r.phone);
        }
        if(!more && pending[head].deferred){
            // A late sample changes the probability law, never the number
            // of seconds measured on a platform or in the trip journal.
            remember(pending[head]);head=(head+1)%Slots;--count;
            return !picking && midRide(files);
        }
        bool opened=false,failed=false;
        auto begin=[&](){if(!opened)opened=search.begin(files);return opened;};
        bool paging=more,changed=false;auto before=ride;NearbyStop station;
        auto proposed=presence;
        if(!paging){
            changed=ride.measured(pending[head],[&](const sd::Observation& o){
                auto s=begin()?search.near(o,&station):sd::Status::Invalid;
                failed=s==sd::Status::Invalid;
                return s==sd::Status::Ok || s==sd::Status::TooDense;
            });
            bool refresh=!failed && !changed && !manual && !picking && (ride.refreshBoarding() ||
                (passage.branchNoise().boarding.refresh && ride.laterPresence(proposed)));
            if(!failed && !changed && !refresh){
                remember(pending[head]);measure(false,station);head=(head+1)%Slots;--count;
                return !picking && midRide(files);
            }
        }
        auto after=paging && page.more() && page.n?&page.trains[page.n-1].match:nullptr;
        auto pick=choice;
        if(log)log->begin(paging?RouteAudit::Page:RouteAudit::Station,
                          paging?RouteAudit::Stamp{now}:RouteAudit::Stamp::fix(pending[head]),manual);
        auto find=[&](){
            if(paging && !ride.size() && choice.moving)
                return moving.page(search,after?page.skipped+page.n:0,staging);
            return search.find(ride,staging,pick,manual,page.table,after,log,proposed);
        };
        if(failed || !begin() || !find() || files.interrupted()){
            if(log)log->finish(page,passage,files.interrupted()?RouteAudit::Interrupted:failed?RouteAudit::StationRead:!opened?RouteAudit::SearchRead:RouteAudit::DetailRead);
            ride=before;staging=page;
            if(files.interrupted())return false;
            error=true;retry=!paging;retryAt=now+30000;more=false;++revision;return true;
        }
        if(!paging){remember(pending[head]);head=(head+1)%Slots;--count;}
        retry=more=error=false;presence=proposed;choice=pick;publish();
        if(!after){prepareLeg(files,true);condition(now);}
        else refreshWinner();
        if(!paging)measure(changed,station);
        if(log)log->finish(page,passage);
        return true;
    }
    // Return true for a completed selection. The last row changes the window on the ranked list.
    bool select(unsigned i,uint32_t now){
        if(i>=rows())return false;
        if(!i)return true;
        if(i==ChangeRow){if(connection.active)changeMode(now);else changeTrains(now);return true;}
        if(manual)return true;
        if(i-FirstTrain>=page.n){more=true;retry=false;return false;}
        choice=page.trains[i-FirstTrain];manual=true;resumeSearch=false;
        publish();passage.clear();loadLeg=page.table==choice.source && page.total>0 && !page.skipped;
        return true;
    }
    ridebook::PickerRoute route(ridebook::RunKey k,const char*& name,const WorldZones& zones)const{
        for(unsigned i=0;i<page.n;++i){
            const auto& t=page.trains[i];if(!ridebook::sameRun(k,key(t)))continue;
            name=t.label;
            auto at=[&](const StopName& s){bool utc;auto sec=local(s,zones,utc);return ridebook::PickerEnd{s.name,sec,true,utc};};
            return {at(t.from),at(t.to)};
        }
        name="";return {{"",0,false},{"",0,false}};
    }
    const char* message()const{
        if(connection.active)return "Train matching paused. GPS recording continues.";
        if(error)return "Check the SD card.";
        if(!ride.size())return "Waiting for a measured station stop.";
        if(page.status==sd::Status::TooDense)return "Busy station. Waiting for another stop.";
        if(page.status==sd::Status::OutsideDates)return "Outside timetable dates.";
        return "No train fits these stops yet.";
    }
    void footer(char (&out)[66],const WorldZones& zones,uint32_t now,bool unassigned=false){
        if(connection.active){std::snprintf(out,sizeof(out),"Between trains  /  Resume matching");return;}
        if(manual && page.status!=sd::Status::Ok && !passage.ready()){std::snprintf(out,sizeof(out),"Selected: %.31s",choice.label);return;}
        if(!page.n){std::snprintf(out,sizeof(out),"%s",message());return;}
        if(!manual && (unassigned || passage.diverted())){
            std::snprintf(out,sizeof(out),"%u possible",page.total);return;
        }
        char lead[30]={},clock[24]={},delta[26]={};
        if(!manual && page.total>1)std::snprintf(lead,sizeof(lead),"%u possible: ",page.total);
        const auto& t=choice;
        if(passage.diverted()){
            // A departure is still selected, but its clock describes a
            // different alignment. Show the destination, not a false ETA.
            std::snprintf(out,sizeof(out),"%.18s > %.39s",t.label,t.to.name);
            return;
        }
        times.update(passage,now);
        auto next=passage.stop(times.next);
        auto to=next?*next:t.next.utc?t.next:t.here;
        unsigned seq=times.first+times.next;
        int64_t arr=to.utc,dep=t.nextDeparture;
        ridebook::CallTimes actual{},est{};
        if(next){
            dep=seq+1<t.run.count?passage.call(times.next).departure:0;
            if(!seq)arr=0;
            actual=measured(t.key(),seq);est=times.at(seq);
        }
        auto time=[&](int64_t plan,uint32_t predicted,uint32_t seen){
            if(!plan)return;
            to.utc=seen?seen:predicted?predicted:plan;
            bool utc;auto sec=local(to,zones,utc);
            auto n=strlen(clock);
            std::snprintf(clock+n,sizeof(clock)-n,"%s%s%02u:%02u%s",n?" / ":"",!seen && (predicted || to.approximate)?"~":"",
                          sec/3600,sec/60%60,utc?"Z":"");
        };
        time(arr,est.arrival,actual.arrival);time(dep,est.departure,actual.departure);
        bool leaving=dep && (times.platform || !arr);
        int64_t plan=leaving?dep:arr;
        auto seen=leaving?actual.departure:actual.arrival,eta=leaving?est.departure:est.arrival;
        if(plan && (seen || eta))mapDelay(delta,int((seen?seen:eta)-plan),seen?"":"~");
        else if(!next && !t.presence)mapDelay(delta,t.match.at.delta,"");
        const char* type=t.usual()?"Usual ":"";
        int room=63-int(strlen(lead)+strlen(type)+strlen(clock)+strlen(delta))-7;
        room=std::max(room,0);int label=std::min({18,int(strlen(t.label)),room/2});
        char line[160];
        std::snprintf(line,sizeof(line),"%s%s%.*s %s %.*s  %s  %s",lead,type,label,t.label,times.platform || !t.next.utc?"@":">",
                      room-label,to.name,clock,delta);
        std::snprintf(out,sizeof(out),"%.63s",line);
    }
};
}
