// SPDX-License-Identifier: GPL-3.0-only
// Included on the application task, after the flash maps and their estimators.
namespace eur=badge::card;
// The journey owns all timetable clocks. Release their allocations
// when the rider returns from a replay to the saved live journey.
struct DropJourney {
    void operator()(eur::CardJourney* p)const{p->~CardJourney();free(p);}
};
std::unique_ptr<eur::CardJourney,DropJourney> cardRide;
badge::MapBuf<eur::Network> cardNet;
eur::RouteAudit* liveAudit=nullptr;
bool awayFromTable=false,awayFromGraph=false,cardPicker=false,visibleCardPicker=false;
unsigned printedRide=0;
bool printedWaiting=false;
#ifdef H752_DARWIN_TRIAL
#include "darwin_fixture.h"
// Decode once in PSRAM. A saved replay and a fresh live ride share the
// immutable tables. Each trajectory has its own departure history.
const ridebook::DarwinPrior* runningTrial(){
    using Table=ridebook::DarwinTable;
    struct Cache {
        Table arrival,pass;
        ridebook::DarwinPrior law{&arrival,&pass,.35f,.35f,true,ridebook::DarwinPrior::Relative};
    };
    static Cache* tables=[]()->Cache*{
        auto p=ps_malloc(sizeof(Cache));
        if(!p){Serial.println("Darwin: allocation failed");return nullptr;}
        auto t=new(p) Cache;
        if(!t->arrival.load(darwin_arrival,sizeof(darwin_arrival),Table::Arrival) ||
           !t->pass.load(darwin_pass,sizeof(darwin_pass),Table::Pass)){
            t->~Cache();free(t);Serial.println("Darwin: invalid tables");return nullptr;
        }
        Serial.printf("Darwin: relative trial, %u B in PSRAM\n",unsigned(sizeof(Cache)));
        return t;
    }();
    return tables?&tables->law:nullptr;
}
#endif
#ifdef H752_WIDE_TRIAL
// Leave room for a second journey on entering saved replay, the next
// graph page and a map plane. Each extra clock owns one stable block.
void* clockBlock(size_t bytes,bool second){
    size_t reserve=sizeof(eur::Network)+field::Plane;
    if(!second)reserve+=sizeof(eur::CardJourney);
    return ESP.getFreePsram()>=reserve+bytes?ps_malloc(bytes):nullptr;
}
void* extraClock(size_t bytes){return clockBlock(bytes,replay.active());}
#endif
bool allocateJourney(){
    if(!cardRide){
        auto p=ps_malloc(sizeof(eur::CardJourney));if(!p)return false;
        cardRide.reset(new(p) eur::CardJourney);
        if(sdOnly && !replay.active())cardRide->passage.audit=liveAudit;
#ifdef H752_JOINT_TRIAL
        if(sdOnly)cardRide->passage.branchNoise(eur::BranchNoise::clockTrial());
#endif
#if defined(ARDUINO_ARCH_ESP32) && defined(H752_DUAL_CLOCKS)
        if(sdOnly)cardRide->passage.dispatch=eur::ClockWorker::dispatch;
#endif
#ifdef H752_WIDE_TRIAL
        if(sdOnly)cardRide->passage.serviceBudget(eur::CardPassage::Limit,extraClock);
#endif
#ifdef H752_DISCOVERY_TRIAL
        cardRide->discoveryNoise({.9f,8});
#endif
#ifdef H752_DARWIN_TRIAL
        cardRide->passage.progressPrior(runningTrial());
#endif
    }
    return true;
}
bool europeanTrack(){return awayFromGraph && (sdOnly || !replay.active()) && sdTerrain.known && sdTerrain.bounds.contains(receiverCentre);}
bool europeanTimes(){
    if(sdOnly)return bool(cardRide);
    return trip.selected.run<0 && cardRide && !replay.active() && (cardRide->manual ||
        (awayFromTable && (sdTerrain.timetableId() || cardRide->visits() || cardRide->error)));
}
bool timedPath(){
    return europeanTimes() && cardRide->passage.ready();
}
// The unidentified rail clock ends as soon as the timetable supplies
// a path. Use the same changeover for forecasts and camera lookahead.
void configureDeparture(){
#ifdef H752_DEPARTURE_TRIAL
    if(sdOnly && cardNet)cardNet->searchMotion(!timedPath());
#endif
    if(!cardNet || !cardRide)return;
    // A revised range solution can rebuild the graph. Restore the motion
    // cells on the resulting anchors before a map or camera query.
    cardRide->ranges.sync(*cardNet);
    if(sdOnly && !cardRide->manual && !cardRide->connection.active && !timedPath())
        cardRide->rollGraph(*cardNet);
}
uint16_t cardRolling(const badge::phone::RollingBatch& batch){
    configureDeparture();
    return cardRide?cardRide->roll(batch,cardNet.get()):0;
}
float automaticRailMass(){
    if(!sdOnly || !cardRide || cardRide->manual || !cardRide->connection.located)return 1;
    return cardRide->connection.active || !cardNet?0:cardNet->modeMass(true);
}
bool cardPosition(badge::MapEstimate& e,ridebook::PositionDensity& d,uint32_t now){
    if(cardRide && cardRide->connection.active)return cardRide->connection.position(e,d,now);
    configureDeparture();
    e={};
    bool dated=timedPath() && cardRide->passage.position(e,d,now,cardNet.get(),cardRide->manual);
    if(europeanTimes() && cardRide->manual){
        if(!dated){e={};e.source="route-unresolved";}
        return dated;
    }
    if(!dated){
        e={};
        if(cardNet && e.network(d,*cardNet,now*.001f,"card-track")){
            e.axes.sweep=[](const void* ctx,field::Axis a,float s,field::TraceSpan& span){
                return static_cast<const eur::Network*>(ctx)->sweep(a,s,span);
            };
        }
    }
    if(!sdOnly || !cardRide)return e.visible();
    return cardRide->connection.position(e,d,now,cardNet?cardNet->modeMass(false):1,automaticRailMass());
}
bool cardEndurance(badge::eco::Scene& s,badge::eco::Policy& policy,uint32_t now){
    if(!timedPath())return false;
    auto& p=cardRide->passage;auto& b=p.active();auto& a=b.anchor;
    s.line=0;s.run=b.trip.selected.run;s.date=b.trip.selected.date;
    s.station=a.station && now-a.at<60000;
    // SD matching may finish after the receiver epoch was counted.
    // Only that exact measurement can contradict a tunnel blackout.
    policy.fixChain=-1;
    if(policy.measured && a.fix.utc && a.at==policy.fixAt){
        policy.fixLine=s.line;policy.fixChain=a.measured();
    }
    float w=p.leadingWeight();
    badge::eco::route(s,now,!p.incomplete() && w>.95f,b.profile.portals(),b.fusion,b.tt,b.trip,a);
    return true;
}
bool cardAhead(field::Pose& ahead,uint32_t now,uint32_t lookMs=25000){
    if((cardRide && cardRide->connection.active) || automaticRailMass()<.5f)return false;
    configureDeparture();
    if(timedPath() && cardRide->passage.diverted()){
        auto& p=cardRide->passage;
        return cardNet && cardNet->predict((now+lookMs)*.001f,ahead,
            cardRide->manual?p.goal(p.forecast(now)):ridebook::RailGoal{});
    }
    if(timedPath() && cardRide->passage.ahead(ahead,now,lookMs))return true;
    return !(europeanTimes() && cardRide->manual) && cardNet && cardNet->predict(now*.001f+lookMs*.001f,ahead);
}
uint64_t cameraRoute(){
    if(!timedPath() || cardRide->passage.diverted() || automaticRailMass()<.5f)return UINT64_MAX;
    auto k=cardRide->passage.leader().key();
    return (uint64_t(k.date)<<32)|uint32_t(k.run);
}
void cardObserve(const badge::RideReading& r,bool onGraph,bool deferred=false,uint32_t delivered=0){
    if((!sdOnly && replay.active()) || !(r.sigma>=0 && std::isfinite(r.sigma)))return;
    if(sdOnly && allocateJourney()){
        if(cardRide->currentLeg(r.tick))cardRide->connection.observe(r);
        if(cardRide->connection.active){
            if(r.fromPhone)cardRide->ranges.solution(int64_t(r.utc)*1000+r.tod%1000);
            return;
        }
    }
    bool old=awayFromGraph;
    awayFromTable=sdOnly || r.loc.s<0;
    awayFromGraph=sdOnly || (awayFromTable && !onGraph);
    if(old!=awayFromGraph){if(cardNet)cardNet->reset();if(!detached && badge::mapView(view))redraw=true;}
    if(awayFromGraph){
        if(!cardNet){auto p=ps_malloc(sizeof(eur::Network));if(p)cardNet.reset(new(p) eur::Network);}
        bool measured=std::isfinite(r.kmh);float v=measured?r.kmh/3.6f:0;
        // A cached sample can precede boot. Convert the tick difference
        // first so it appears before the newest graph epoch at t >= 0.
        float t=deferred?float(int64_t(delivered)-uint32_t(delivered-r.tick))*.001f:r.tick*.001f;
        if(cardNet)cardNet->observe({t,r.raw,r.course*v,r.sigma,measured,measured?v:-1.f,r.uncertainty},r.fromPhone,
                                    int64_t(r.utc)*1000+r.tod%1000);
    }
    if(!awayFromTable && !cardRide && !trip.place.id)return;
    if(!allocateJourney())return;
    eur::sd::ReceiverEpoch epoch{r.latE5,r.lonE5,r.utc,r.tick,r.kmh,r.sigma,r.fromPhone,
                                 uint16_t(r.tod%1000),deferred,r.course.x,r.course.y};
    epoch.request=r.request;epoch.uncertainty=r.uncertainty;
    if(!awayFromTable && cardRide->buffering())cardRide->field(epoch,timetable,trip.place.id);
    else cardRide->add(epoch);
}
// Use the original measurement tick for every branch. A network location
// supplies neither a receiver epoch nor a new standing/dwell observation.
bool cardProvider(const badge::ProviderLocation& p,uint32_t now,
                  void (*before)(const badge::RideReading&)=nullptr,uint32_t request=0){
    if(!sdOnly || now-p.tick>INT32_MAX || !allocateJourney() || !cardRide->currentLeg(p.tick))return false;
    auto& j=*cardRide;auto s=j.providers.add(p,request);
    if(!s || !(s->power>0))return false;
    auto raw=eur::RailChart::point(s->fix.lon,s->fix.lat);
    badge::RideReading r{};r.raw=raw;r.tick=p.tick;r.sigma=s->effectiveSigma();r.kmh=NAN;
    if(before)before(r);
    j.connection.observe(r,true);
    if(!j.connection.active){
        j.providers.condition(j.passage);j.refreshWinner();
        // Keep the untimed network available for a cold start or diversion.
        // On a warm graph, score the resident tracks without moving the GPS clock.
        if(!hasFix){receiverCentre=raw;awayFromGraph=awayFromTable=true;}
        if(!cardNet){auto mem=ps_malloc(sizeof(eur::Network));if(mem)cardNet.reset(new(mem) eur::Network);}
        float t=float(int64_t(now)-uint32_t(now-p.tick))*.001f;
        if(cardNet)cardNet->observe({t,raw,{},s->effectiveSigma(),false,-1},true,0,true);
    }
    return true;
}
// USB diagnostic: keep both test stops in a separate reader. Only the detached camera can change.
bool previewAtlas(badge::Page& page){
    auto start=millis();auto before=sdTerrain.starts,bytes=sdTerrain.readBytes;
    sdTerrain.beginFrame();bool opened=sdTerrain.open(relief);
    bool ok=false,manual=false;eur::CardTrain pick;unsigned matches=0;
    if(opened && sdTerrain.timetableId()){
        auto p=ps_malloc(sizeof(eur::RideLookup));
        if(p){
            badge::MapBuf<eur::RideLookup> temp(new(p) eur::RideLookup);
            eur::sd::StationRide ride;eur::TrainPage result;
            const eur::sd::Observation stops[]={{4583210,903180,1797156780,eur::sd::Event::Arrival},
                                              {4580900,907230,1797157260,eur::sd::Event::Arrival}};
            ok=ride.restore(stops,2) && temp->begin(sdTerrain.rideFiles()) && temp->find(ride,result,pick,manual);
            matches=result.total;
        }
    }
    sdTerrain.finish(relief);
    Serial.printf("SDCHECK read=%u matches=%u train=%s next=%s minutes=%d mounts=%u bytes=%u elapsed_ms=%u\n",
        unsigned(ok),matches,pick.label,pick.next.name,pick.minutes(),unsigned(sdTerrain.starts-before),
        unsigned(sdTerrain.readBytes-bytes),unsigned(millis()-start));
    auto centre=book.project(-5.4319,56.8724);
    if(!opened || !sdTerrain.known || !sdTerrain.bounds.contains(centre))return false;
    page={int32_t(lroundf(centre.x)),int32_t(lroundf(centre.y)),3,0,1,0,0,0,0};return true;
}
// USB zoom check: reproduce dense stations and the two overview grids.
bool previewZoom(badge::Page& page,unsigned i){
    struct Sample {double lon,lat;float scale;};
    constexpr Sample samples[]={{8.54,47.378,1.6f},{-.12613,51.5314,12},{-.12613,51.5314,56.77f},
                               {-.12613,51.5314,184},{8.54,47.378,515},{8.65,50.11,850}};
    auto& at=samples[i%(sizeof(samples)/sizeof(*samples))];
    auto c=book.project(at.lon,at.lat);
    if(!sdTerrain.known || !sdTerrain.bounds.contains(c))return false;
    page={int32_t(lroundf(c.x)),int32_t(lroundf(c.y)),at.scale,.6f,.8f,0,0,0,0};return true;
}
bool serviceTimetable();
bool serviceReceiver();
void cardWork(uint32_t now,bool savedReplay=false){
    if(touchMap || ui.occupied())return;
    if(cardRide && cardRide->resumeMotion() && !cardRide->motionPending() &&
       !detached && badge::mapView(view))redraw=true;
    if(!hasFix && !(cardRide && (cardRide->manual || cardRide->providers.available())))return;
    if(cardRide && cardRide->useRange())
        Serial.printf("PHONE range resumed generation=%u evicted=%u\n",cardRide->passage.generation(),cardRide->ranges.evicted);
    if(cardRide && cardRide->connection.active)return;
    if(cardNet && cardRide && !cardRide->manual && !timedPath()){
        configureDeparture();
        auto& bank=cardRide->ranges;
        uint32_t start=millis();
        if(bank.graph(*cardNet)){
            Serial.printf("PHONE graph epochs=%u passes=%u channels=%u elapsed_ms=%u\n",
                          bank.graphEpochs,bank.graphPasses,bank.filter.panel.n,unsigned(millis()-start));
            if(!detached && badge::mapView(view))redraw=true;
        }
    }
    uint32_t started=millis();
    bool probe=(awayFromTable || (cardRide && cardRide->manual)) && sdTerrain.canProbe(savedReplay?started:now);
    bool picking=!savedReplay && view==View::Trains && cardPicker;
    bool lookup=cardRide && cardRide->hasWork(picking) && sdTerrain.timetableId();
    bool network=cardNet && europeanTrack() && cardNet->due(now);
    if(!probe && !lookup && !network)return;
    sdTerrain.beginFrame();
    if(probe && sdTerrain.open(relief)){
        if(!detached && badge::mapView(view))redraw=true;
        network=cardNet && europeanTrack() && cardNet->due(now);
        lookup=cardRide && cardRide->hasWork(picking) && sdTerrain.timetableId();
    }
    if(network){
        // A speculative track read can finish under a stationary camera.
        // The next position query picks up the extended rails.
        bool anchor=cardNet->fetchingAnchor();
        if(cardNet->refresh(now,sdTerrain.trackFile()) && anchor && !detached && badge::mapView(view))redraw=true;
    }
    if(lookup){
        auto& j=*cardRide;j.bind(sdTerrain.timetableId());unsigned before=sdTerrain.starts;
        if(view==View::Trains && cardPicker && j.changingPage())ui.load(true);
        if(sdOnly && !replay.active())sdTerrain.service=serviceTimetable;
        if(j.tick(now,sdTerrain.rideFiles(),picking,cardNet.get())){
            if(j.error)sdTerrain.invalidate();
            Serial.printf("SDTIMES visits=%u matches=%u shown=%u source=%u status=%s mount=%u elapsed_ms=%u\n",
                j.visits(),j.page.total,j.page.n,j.page.table,j.error?"read-error":eur::sd::message(j.page.status),sdTerrain.starts-before,unsigned(millis()-started));
            if(view==View::Trains && cardPicker){nav.sheet=0;++pickerEdition;redraw=true;}
            if(view==View::Trip)redraw=true;
        }
    }
    sdTerrain.finish(relief);
}
badge::ServiceLabels mapStops(ridebook::RunPlan plan,int call){
    if(!europeanTimes())return {&timetable,plan,call};
    if(timedPath()){
        auto& b=cardRide->passage.active();return {&b.tt,b.plan(),call};
    }
    badge::ServiceLabels labels;auto& t=cardRide->choice;unsigned i=0;
    for(auto stop:{&t.next,&t.here,&t.to,&t.from})if(stop->mapped())
        labels.stops[i++]={book.project(stop->lon*.00001,stop->lat*.00001),stop->name};
    return labels;
}
void drawCardPicker(badge::CardInk& ink){
    auto& j=*cardRide;
    badge::drawTrains(ink,timetable,j.list,nav.sheet,j.pinned(),j.message(),badge::mapView(pickerParent),false,
        j.page.n && j.page.trains[0].usual(),ends,[](ridebook::RunKey k,const char*& name){return cardRide->route(k,name,zones);},!j.error,sdOnly && !replay.active(),true,j.connection.active);
}
