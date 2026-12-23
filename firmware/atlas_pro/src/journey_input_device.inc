// SPDX-License-Identifier: GPL-3.0-only
// A late Android position can update the rail law, but cannot create
// platform time in the past. This is the delivery path for both sources.
void phoneObservation(const badge::NavFix& f,uint32_t measured,uint32_t now,bool historical,uint32_t request=0){
    const bool newest=!hasFix || int32_t(measured-lastFix)>0;
    const bool forward=newest && !historical;
    if(forward)observeFix(f,measured,true,request);
    else{
        auto reading=badge::rideReading(f,measured,book.project(f.lon,f.lat),{},regions.active());
        reading.fromPhone=true;reading.request=request;
        if(f.hasCourse){
            float angle=f.course*(PI/180);reading.course={sinf(angle),cosf(angle)};
        }
        // A cold badge can acquire a rail prior from a cached position.
        // Keep its actual age for search, power and motion decisions.
        if(newest){receiverCentre=reading.raw;if(!replay.active())lastRadius=f.sigma;sawCentre=hasFix=true;lastFix=reading.tick;}
        flightFix(reading);
        if(newest)checkPrediction(reading);
        cardObserve(reading,false,true,now);
    }
    redraw=true;
}
namespace saved {
void fix(const Input& e){
    badge::NavFix f;
    if(e.phoneRadius){
        f.lat=e.y*1e-7;f.lon=e.x*1e-7;
        f.sigma=ridebook::PositionNoise::android(e.phoneRadius);
    }else{
        field::V p{float(e.x),float(e.y)};
        f.lat=eur::RailChart::latitude(p);f.lon=eur::RailChart::longitude(p);f.sigma=e.sigma;
    }
    f.hasPrecision=true;f.utc=e.tod;f.unixSeconds=e.utc;
    f.hasSpeed=e.speed>=0;f.hasCourse=e.course>=0;f.uncertainty=e.uncertainty;
    if(f.hasSpeed)f.speed=e.speed*.1f;
    if(f.hasCourse)f.course=e.course;
    uint32_t measured=e.when-e.age;
    if(e.flags&64)phoneObservation(f,measured,e.when,e.flags&1);
    else observeFix(f,measured,false);
}
void rider(const Input& e){
    auto& j=*cardRide;
    rideEpochs.finish(recordRide);
    if(e.flags&64){
        if(j.connection.active!=!(e.flags&32))connectionMode(e.when);
    }else if(e.flags&32)pickCardTrain(eur::CardJourney::ChangeRow,e.when);
    else if(e.flags&1){
        bool restored=false,partial=false;
        sdTerrain.beginFrame();
        if(sdTerrain.open(relief) && sdTerrain.timetableId()){
            j.bind(sdTerrain.timetableId());
            restored=eur::RecordedChoice::apply(j,sdTerrain.rideFiles(),e,partial);
        }
        sdTerrain.finish(relief);
        if(!restored || partial)++tape->unresolved;
        Serial.printf("INPUT choice=%u restored=%d partial=%d label=%s\n",unsigned(e.choice.run),restored,partial,j.choice.label);
    }
    strip.reset();aheadMap::forget();++pickerEdition;nav.sheet=0;
    if(view==View::Calls)openCalls(e.when);
    redraw=true;
}
// Rebuild the badge horizon observation from actual GSV bearings. Orbit
// predictions or the original matched site would leak a location into this run.
void directions(const Input& e,const badge::phone::Sky* phone=nullptr){
    ++tape->skies;
#ifdef H752_GNSS_LAB
    auto files=sdTerrain.rideFiles();
    if(!timedPath() || !files.refs || !files.refs->sky.bytes)return;
    auto& rf=phone?cardRide->phoneRadio:cardRide->radio;
    auto at=phone?phone->at:e.tod;
    if((!phone && hasFix && int32_t(at-lastFix)<12000) || !rf.available(at))return;
    if(!skyline){
        auto mem=ps_malloc(sizeof(Skyline));if(!mem)return;
        skyline.reset(new(mem) Skyline);
    }
    auto& scan=skyline->scan;scan.reset();
    scan.missingPower=phone?cardRide->ranges.filter.missingPower:0;
    if(phone){
        for(unsigned i=0;i<phone->n;++i){auto r=phone->rays[i];scan.add(2*r.az,r.el,r.cn);}
    }else e.channels.each([&](unsigned az,unsigned el,unsigned cn){scan.add(az,el,cn);});
    if(!scan.n)return;
    auto start=millis();sdTerrain.beginFrame();
    bool used=skyline->terrain.condition(cardRide->passage,rf,scan,at,files,
        [&](){return e.when;},[&](){return ui.waiting() || millis()-start>=900;});
    sdTerrain.finish(relief);
    if(used){cardRide->refreshWinner();++tape->votes;}
#endif
}
void pump(uint32_t real){
    auto& t=*tape;auto& c=t.clock;
    if(c.error || c.finished)return;
    // Do not outrun the receiver epoch queue or read RID with the atlas mounted.
    bool busy=ui.occupied() || touchMap || cardRide->motionPending() ||
              (cardRide->hasWork() && !cardRide->error && sdTerrain.timetableId()
                      && (hasFix || cardRide->manual) && !cardRide->connection.active);
    c.advance(real,busy);
    if(busy || c.paused || lowPower || tripped)return;
    for(unsigned n=0;n<12;++n){
        if(t.empty() && !t.ended()){
            const auto before=millis();
            if(!rideCard.playback([&](const char* drive){return t.fill(drive);})){
                c.error=true;redraw=true;status();return;
            }
            t.readMs+=millis()-before;
        }
        if(t.ended()){
            rideEpochs.finish(recordRide);c.finished=true;c.skip=Timeline::None;
            redraw=true;status();return;
        }
        if(t.empty())return; // A bounded read can contain only output or fragments.
        auto& e=t.peek();auto skip=c.skip;
        if(!c.started)c.start(real,e.when);
        bool lead=c.priming;
        if(!c.due(e)){
            if(lead && !c.priming){
                // The card filter keeps all earlier evidence. The separate
                // replay meter starts counting at the boarding platform.
                rideEpochs.finish(recordRide);rideEpochs={};
                new(&trip) ridebook::RideSession;
                new(&trip.meter) ridebook::RideMeter(c.tick);
                trip.lastAt=c.tick;trip.started=true;trip.startUtc=c.utc();
                new(&cardRide->stops) badge::MeasuredStops;
                cardRide->connection.completed=0;
                if(cardRide->connection.active)cardRide->connection.boundary=c.tick;
                c.last=millis();
                Serial.printf("INPUT ready elapsed_ms=%u fills=%u rows=%u read_ms=%u\n",
                    unsigned(c.last-c.openingAt),t.fills,t.rows,t.readMs);
                if(view==View::Playback && !c.skip)selectView(nav.lastMap);
                redraw=true;status();
            }else if(c.finished){rideEpochs.finish(recordRide);redraw=true;status();}
            return;
        }
        if(skip!=c.skip){
            // Return on the requested observation, unless the rider chose
            // another page during the seek.
            if(view==View::Playback)selectView(nav.lastMap);
            redraw=true;
        }
        t.consume();
        if(c.stamp)gpsClock.known=true;
        switch(e.kind){
        case Input::Fix:
            ++t.fixes;fix(e);return;
        case Input::Radio:{
            badge::SkyReading skyNow;
            auto& rf=e.rf;
            skyNow.systems=rf.systems;skyNow.listed=rf.listed==255?-1:rf.listed;skyNow.bySystem[1]=rf.glo;
            skyNow.signal=rf.signal;skyNow.over25=rf.good;skyNow.quality=rf.quality;skyNow.used=rf.used;
            nmea.used=rf.used;nmea.view=skyNow.listed;nmea.quality=rf.quality;
            radioObservation(e.when,skyNow);++t.reports;
            break;
        }
        case Input::Rider:
            ++t.actions;rider(e);status();return;
        case Input::Wake:
            if(e.age<INT32_MAX){
                rideEpochs.finish(recordRide);rideEpochs={};cardRide->gap();
                auto age=e.age;
                if(c.trimmed && !c.priming)age=std::min(age,e.when-c.firstTick);
                trip.pause(e.when-age);trip.wake(e.when,age);
            }
            return;
        case Input::Channel:
            if(cardRide && cardRide->currentLeg(e.channel.at) &&
               cardRide->ranges.take(e.channel))cardRide->useRange();
            return;
        case Input::Rolling:cardRolling(e.rolling);return;
        case Input::Provider:cardProvider(e.provider,e.when);return;
        case Input::Directions:directions(e);return;
        case Input::Survey:
            if(!t.phoneSky.take(e.survey))break;
            if(timedPath()){
                auto& s=t.phoneSky.sky;
                bool used=cardRide->ranges.filter.survey(cardRide->passage,s,cardRide->phoneRadio,automaticRailMass());
                if(t.phoneSky.terrain())directions(e,&s);
                if(used)cardRide->refreshWinner();
            }
            return;
        case Input::Clock:break;
        case Input::Kinds:return;
        }
    }
}
}
