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
    return cardRide && !replay.active() && (cardRide->manual ||
        (awayFromTable && (sdTerrain.timetableId() || cardRide->visits() || cardRide->error)));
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
    if(!awayFromTable && !(cardRide && cardRide->manual))return;
    if(!cardRide){auto p=ps_malloc(sizeof(eur::CardJourney));if(p)cardRide.reset(new(p) eur::CardJourney);}
    if(cardRide)cardRide->add({r.latE5,r.lonE5,r.utc,r.tick,r.kmh,r.sigma});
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
        if(j.tick(now,sdTerrain.rideFiles())){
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
        j.page.n && j.page.trains[0].usual(),ends,[](ridebook::RunKey k,const char*& name){return cardRide->route(k,name,zones);},!j.error);
}
