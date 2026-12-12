// SPDX-License-Identifier: GPL-3.0-only
// Keep the interactive query separate from both the current pin and the receiver log.
badge::boarding::Screen stationSearch(regions,places);
void boardingInput(badge::Target target,uint32_t now){
    using badge::Tap;
    auto& s=stationSearch;auto& d=s.dir;
    auto open=[&](View v){s.open(v);selectView(v);};
    auto scan=[&](View v){
        if(!s.observed)s.observed=uint32_t(time(nullptr));
        d.scan(annual.p,annual.len,s.start,s.end,s.observed,s.relation,s.delay);
        open(v);
    };
    switch(target.tap){
    case Tap::Find:
        if(!replay.active()){s.relation=badge::boarding::Relation::Here;s.delay=0;open(View::Board);}
        break;
    case Tap::Menu:
        if(view==View::Board){selectView(View::Trains);scanTrains(now,nav.sheet,true);}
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
            s.start=s.hits[i];auto utc=time(nullptr);
            if(!badge::GpsClock::valid(utc)){open(View::SetClock);break;}
            if(!gpsClock.known){gpsClock.known=true;zone.fix(s.zoneId(zones),utc);}
            scan(View::Alight);
        }else if(view==View::Alight){s.end=s.hits[i];scan(View::Departures);}
        else{
            auto& row=d.rows[i];bool same=row.line==regions.active();
            if(!switchLine(row.line)){d.complete=false;break;}
            seat={};
            if(!same){trip.changeLine();motion={};live={};radioTrack={};}
            if(!same || (anchor.fix.utc<row.observed && now-anchor.at>3000))anchor={};
            through.n=0;trip.selected=row.key;++trip.revision;trip.hint=row;
            trip.hint.utcMs=badge::clockUs()/1000;trip.hint.at=millis();
            trip.joint.n=0;
            if(radioTrack.line()==row.line)ridebook::RailFusion::condition(timetable,trip,anchor,now,radioTrack,portals);
            railFusion.reset();strip.reset();probe.report(now);
            junctionCount=-1;contender={};lineVotes=0;pendingLine=-3;detached=false;
            flightEvent(now,4);selectView(nav.lastMap==View::Endurance?View::Terrain:nav.lastMap);
        }
        break;}
    default:break;
    }
}
