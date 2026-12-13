// SPDX-License-Identifier: GPL-3.0-only
// Included on the application task, after the flash maps and their estimators.
namespace eur=badge::card;
badge::MapBuf<eur::CardJourney> cardRide;
badge::MapBuf<eur::Network> cardNet;
bool awayFromTable=false,awayFromGraph=false,cardPicker=false,visibleCardPicker=false;
unsigned printedRide=0;
bool printedWaiting=false;
bool europeanTrack(){return awayFromGraph && !replay.active() && sdTerrain.known && sdTerrain.bounds.contains(receiverCentre);}
bool europeanTimes(){
    return trip.selected.run<0 && cardRide && !replay.active() && (cardRide->manual ||
        (awayFromTable && (sdTerrain.timetableId() || cardRide->visits() || cardRide->error)));
}
// The last measured position selects the geometry. A gap on a timed
// path can extend past a fork or the edge of the local rail tile.
bool timedPath(uint32_t now,uint32_t lastFix){
    return now-lastFix>3000 && europeanTimes() && cardRide->passage.follows(lastFix);
}
bool cardPosition(badge::MapEstimate& e,ridebook::PositionDensity& d,uint32_t now,uint32_t lastFix){
    if(timedPath(now,lastFix) && e.network(d,cardRide->passage,(now-lastFix)*.001f,"card-route",{},INFINITY)){
        e.train.pastEnd=e.pose.state==field::Stale;
        return true;
    }
    return cardNet && e.network(d,*cardNet,now*.001f,"card-track");
}
bool cardAhead(field::Pose& ahead,uint32_t now,uint32_t lastFix){
    field::Component c;
    if(timedPath(now,lastFix) && cardRide->passage.component((now-lastFix)*.001f+25,0,c)){
        ahead=c.mean;return true;
    }
    return cardNet && cardNet->predict(now*.001f+25,ahead);
}
void cardObserve(const badge::RideReading& r,bool onGraph){
    if(replay.active() || !(r.sigma>=0 && r.sigma<=60))return;
    bool old=awayFromGraph;
    awayFromTable=r.loc.s<0;
    awayFromGraph=awayFromTable && !onGraph;
    if(old!=awayFromGraph){if(cardNet)cardNet->reset();if(!detached && badge::mapView(view))redraw=true;}
    if(awayFromGraph){
        if(!cardNet){auto p=ps_malloc(sizeof(eur::Network));if(p)cardNet.reset(new(p) eur::Network);}
        bool measured=std::isfinite(r.kmh);float v=measured?r.kmh/3.6f:0;
        if(cardNet)cardNet->observe({r.tick*.001f,r.raw,r.course*v,r.sigma,measured,measured?v:-1.f});
    }
    if(!awayFromTable && !cardRide && !trip.place.id)return;
    if(!cardRide){auto p=ps_malloc(sizeof(eur::CardJourney));if(p)cardRide.reset(new(p) eur::CardJourney);}
    if(!cardRide)return;
    eur::sd::ReceiverEpoch epoch{r.latE5,r.lonE5,r.utc,r.tick,r.kmh,r.sigma};
    if(!awayFromTable && cardRide->buffering())cardRide->field(epoch,timetable,trip.place.id);
    else cardRide->add(epoch);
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
void cardWork(uint32_t now){
    if(!hasFix || touchMap || ui.occupied())return;
    bool probe=(awayFromTable || (cardRide && cardRide->manual)) && sdTerrain.canProbe(now);
    bool lookup=cardRide && cardRide->hasWork() && sdTerrain.timetableId();
    bool network=cardNet && europeanTrack() && cardNet->due(now);
    if(!probe && !lookup && !network)return;
    sdTerrain.beginFrame();
    if(probe && sdTerrain.open(relief)){
        if(!detached && badge::mapView(view))redraw=true;
        network=cardNet && europeanTrack() && cardNet->due(now);
        lookup=cardRide && cardRide->hasWork() && sdTerrain.timetableId();
    }
    if(network && cardNet->refresh(now,sdTerrain.trackFile())){
        if(!detached && badge::mapView(view))redraw=true;
    }
    if(lookup){
        auto& j=*cardRide;j.bind(sdTerrain.timetableId());unsigned before=sdTerrain.starts;
        if(view==View::Trains && cardPicker && j.changingPage())ui.load(true);
        if(j.tick(now,sdTerrain.rideFiles(),view==View::Trains && cardPicker)){
            if(j.error)sdTerrain.invalidate();
            Serial.printf("SDTIMES visits=%u matches=%u shown=%u source=%u status=%s mount=%u elapsed_ms=%u\n",
                j.visits(),j.page.total,j.page.n,j.page.table,j.error?"read-error":eur::sd::message(j.page.status),sdTerrain.starts-before,unsigned(millis()-now));
            if(view==View::Trains && cardPicker){nav.sheet=0;++pickerEdition;redraw=true;}
            if(view==View::Trip)redraw=true;
        }
    }
    sdTerrain.finish(relief);
}
badge::ServiceLabels mapStops(ridebook::RunPlan plan,int call){
    if(!europeanTimes())return {&timetable,plan,call};
    badge::ServiceLabels labels;auto& t=cardRide->choice;unsigned i=0;
    for(auto stop:{&t.next,&t.here,&t.to,&t.from})if(stop->mapped())
        labels.stops[i++]={book.project(stop->lon*.00001,stop->lat*.00001),stop->name};
    return labels;
}
void drawCardPicker(badge::CardInk& ink){
    auto& j=*cardRide;
    badge::drawTrains(ink,timetable,j.list,nav.sheet,j.pinned(),j.message(),badge::mapView(pickerParent),false,
        j.page.n && j.page.trains[0].usual(),ends,[](ridebook::RunKey k,const char*& name){return cardRide->route(k,name,zones);},!j.error,false);
}
