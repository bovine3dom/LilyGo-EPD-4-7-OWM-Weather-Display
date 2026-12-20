// SPDX-License-Identifier: GPL-3.0-only
// Keep the interactive query separate from both the current pin and the receiver log.
#ifndef H752_EUROPE
badge::boarding::Screen stationSearch(regions,places);
#else
badge::boarding::Screen stationSearch;
void show(uint32_t now);
// Paint edits during the scan. Rows and navigation actions stay with
// the main loop, after the directory is complete and SPI has closed.
bool serviceKeyboard(){
    serviceReceiver();
    auto a=ui.takeEdits();
    if(a.edits){
        stationSearch.edit(View::Alight,a.keys,a.edits);nav.sheet=0;
        redraw=true;show(millis());ui.load(false);
    }
    return !ui.leavingSearch();
}
void beginDestinations(uint32_t now){
    stationSearch.beginDestinations();selectView(View::Alight);
    show(now);ui.load(false);
}
#endif
void boardingInput(badge::Target target,uint32_t now,int64_t (*clock)()=badge::clockUs){
    using badge::Tap;
    auto& s=stationSearch;auto& d=s.dir;
    auto open=[&](View v){s.open(v);selectView(v);};
    auto scan=[&](View v){
        if(!s.observed)s.observed=uint32_t(clock()/1000000);
#ifdef H752_EUROPE
        if(view==View::Board || view==View::SetClock){
            if(v==View::Alight)beginDestinations(now);
            else ui.load(true);
            sdTerrain.beginBoard();
            sdTerrain.service=v==View::Alight?serviceKeyboard:serviceReceiver;
            bool loaded=cardRide && sdTerrain.open(relief) && sdTerrain.timetableId() &&
                cardRide->board(d,sdTerrain.rideFiles(),s.start,s.observed,s.relation,s.delay);
            sdTerrain.finish(relief);
            if(v==View::Alight && ui.leavingSearch())return;
            if(!loaded){d.complete=false;d.n=0;open(View::Departures);return;}
            if(v==View::Alight){s.finishDestinations();redraw=true;return;}
        }
        if(v==View::Departures)d.filter(s.end,zones);
#else
        d.scan(annual.p,annual.len,s.start,s.end,s.observed,s.relation,s.delay);
#endif
        open(v);
    };
    switch(target.tap){
    case Tap::Find:
        if(!replay.active()){
#ifdef H752_EUROPE
            ui.load(true);sdTerrain.beginBoard();
            sdTerrain.service=serviceReceiver;
            if((sdTerrain.known || sdTerrain.open(relief)) && sdTerrain.timetableId())d.begin(sdTerrain.rideFiles());
            sdTerrain.finish(relief);
#endif
            s.relation=badge::boarding::Relation::Here;s.delay=0;open(View::Board);
        }
        break;
    case Tap::Menu:
        if(view==View::Board){
#ifdef H752_EUROPE
            d.close();
#endif
            selectView(View::Trains);scanTrains(now,nav.sheet,true);
        }
        else if(view==View::Departures){s.end=badge::boarding::Count;scan(View::Alight);}
        else open(View::Board);
        break;
    case Tap::Relation:if(view==View::Board && target.i<3)s.relation=badge::boarding::Relation(target.i);break;
    case Tap::Delay:if(view==View::Board)s.chooseDelay(target.i);break;
    case Tap::Prev:if(nav.sheet>=badge::resultCount(view))nav.sheet-=badge::resultCount(view);break;
    case Tap::Next:if(nav.sheet+badge::resultCount(view)<s.count(view))nav.sheet+=badge::resultCount(view);break;
    case Tap::Any:scan(View::Departures);break;
    case Tap::Key:
        if(view==View::SetClock && target.i==11){
            if(!gpsClock.known){
                auto utc=s.clockUTC(zones);
                if(!utc || !badge::setClockUs(int64_t(utc)*1000000)){s.error=true;break;}
                gpsClock.known=true;zone.fix(s.zoneId(zones),utc);
            }
            scan(View::Alight);
        }else{s.key(view,target.i);nav.sheet=0;}
        break;
    case Tap::Result:{
        unsigned i=nav.sheet+target.i;if(i>=s.count(view))break;
        if(view==View::Board){
            s.start=s.hits[i];auto utc=clock()/1000000;
            if(!badge::GpsClock::valid(utc)){open(View::SetClock);break;}
            if(!gpsClock.known){gpsClock.known=true;zone.fix(s.zoneId(zones),utc);}
            scan(View::Alight);
        }else if(view==View::Alight){s.end=s.hits[i];scan(View::Departures);}
        else{
#ifdef H752_EUROPE
            ui.load(true);sdTerrain.beginBoard();
            sdTerrain.service=serviceReceiver;
            bool ok=sdTerrain.open(relief) && sdTerrain.timetableId() && d.boundTo(sdTerrain.rideFiles());
            if(ok){
                cardRide->bind(sdTerrain.timetableId());
                ok=cardRide->fromStation(sdTerrain.rideFiles(),d.rows[i].pick,clock()/1000,millis());
            }
            sdTerrain.finish(relief);
            if(!ok){d.complete=false;break;}
            if(!hasFix)zone.fix(s.zoneId(zones),s.observed);
            d.close();detached=false;
#else
            auto& row=d.rows[i];bool same=row.line==regions.active();
            if(!switchLine(row.line)){d.complete=false;break;}
            seat={};
            if(!same){trip.changeLine();motion={};live={};radioTrack={};}
            if(!same || row.replacesPosition(anchor.fix.utc))anchor={};
            trip.pin(row.key,row);
            trip.hint.utcMs=clock()/1000;trip.hint.at=millis();
            if(radioTrack.line()==row.line)ridebook::RailFusion::condition(timetable,trip,anchor,now,radioTrack,portals);
            railFusion.reset();strip.reset();probe.report(now);
            junctionCount=-1;contender={};lineVotes=0;pendingLine=-3;detached=false;
#endif
            flightEvent(now,4);selectView(nav.lastMap==View::Endurance?View::Terrain:nav.lastMap);
        }
        break;}
    default:break;
    }
}
