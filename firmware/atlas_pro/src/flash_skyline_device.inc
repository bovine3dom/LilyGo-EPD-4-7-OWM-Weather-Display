// SPDX-License-Identifier: GPL-3.0-only
// Freeze the observed sky and the current rail cells before starting the tile walk.
struct ShadowTrial {
    badge::FlashSkyline scan;
    badge::SkyChannels channels;
    badge::FlightRow row;
    uint32_t attempted=0,frameAt=0,total=0,peak=0;
    uint8_t seen=0;
    bool pending=false,compare=false,record=false,frozen=false;
    ridebook::RailView panel;
    badge::MapBuf<badge::FlashHorizon> sites;
    bool freeze(uint32_t now,int line){
        if(line<0 || radioTrack.line()!=line || row.tod<12000)return false;
        auto r=sky.sample(now);
        if(!radioTrack.consistent(now,r.systems,r.listed,r.signal,r.over25,r.quality))return false;
        bool needed[72]{};
        if(!panel.freeze(railFusion,timetable,trip,anchor,now,radioTrack,portals,scan.rays(needed)))return false;
        if(panel.count && !sites){
            auto mem=ps_malloc(sizeof(badge::FlashHorizon)*ridebook::RailView::Sites);
            if(!mem)panel.count=0;
            else sites.reset(new(mem) badge::FlashHorizon[ridebook::RailView::Sites]);
        }
        for(unsigned j=0;j<panel.count;++j){
            auto q=regions.pose(line,panel.chain[j],1,0,field::Coasting).p;
            sites.get()[j].begin(q.x,q.y,needed);
        }
        return panel.count || panel.comparesBore();
    }
    static bool surface(int line,float s){
        auto a=portals.at(line,s);
        return a.kind==ridebook::RailPortals::Open && s-a.lo>=100 && a.hi-s>=100;
    }
    bool start(uint32_t now){
        frozen=false;
        auto e=positionAt(now);
        auto p=e.pose.p;
        bool located=e.visible() || skySurvey.reference(now,p.x,p.y);
        if(!located || !(fabsf(p.x)<1000000 && fabsf(p.y)<1000000)){
            located=false;p={};
        }
        scan.reset();channels.reset();seen=0;
        ridebook::sky::Site observer(9.f+p.x/(111320.f*.68072087f),47.1f+p.y/111132.f);
        sky.directions(now,[&](unsigned group,unsigned sv,unsigned az,unsigned el,unsigned cn,bool blank){
            ++seen;
            channels.add(group,sv,az,el,cn,blank);
            ridebook::sky::Bearing b;
            if(el)scan.add(az,el,cn);
            else if(located && group==0 && skySurvey.forecast(now,sv,observer,b) && b.el>0)
                scan.add(lroundf(b.az),lroundf(b.el),cn,b.guard);
        });
        row={};row.boot=bootId;row.ms=now;row.tod=hasFix?now-lastFix:UINT32_MAX;
        if(gpsClock.known)row.utc=uint32_t(time(nullptr));
        if(!located)return true; // Record the cold-start direction supply, with all terrain calls unknown.
        row.flags=e.visible()?(row.tod<=3000?1:2):3; // recent fix, estimated pose, receiver reference
        row.x=lroundf(p.x);row.y=lroundf(p.y);
        int line=regions.active();
        if(e.queried && e.train.point.ok && !e.train.pastEnd && freeze(now,line)){
            frozen=true;row.kind=17;row.line=line;row.prior=lroundf(e.train.point.chain);
            auto train=trip.displayTrain();if(train.run>=0)row.run=train.run;
            row.spread=std::min(65534L,lroundf(e.train.positionSpread));
            return true;
        }
        if(!record)return false;
        auto loc=regions.on(line,p,{},0,0,160).loc;
        if(loc.s>=0 && portals.count(line)){
            if(!surface(line,loc.s))return false;
            row.flags|=4;row.line=line;row.chain=lroundf(loc.s);
            if(scan.n)for(unsigned j=1;j<=2;++j){
                float s=loc.s+(j==1?-2000:2000);
                if(surface(line,s)){
                    auto q=regions.pose(line,s,1,0,field::Coasting).p;
                    scan.sites[j].begin(q.x,q.y);
                }
            }
        }
        if(scan.n)scan.sites[0].begin(p.x,p.y);
        return true;
    }
    void tick(uint32_t now){
        if(!pending && now-attempted<30000)return;
        if(testOwns || tripped || !rail || lowPower || replay.active() || ecoActive ||
           view==View::Endurance || bench.phase!=badge::Bench::Idle){
            pending=false;return;
        }
        if(pending && now-row.ms>4500){pending=false;return;}
        if(frameAt==lastTick || now-lastTick>=22 || redraw || ui.occupied() || receiverBusy() || Serial1.available())return;
        frameAt=lastTick;
        uint32_t begin=micros();
        if(!pending){
            attempted=now;
            record=rideMedia.room(1+badge::SkyChannels::MaxRows+badge::RawFlight::RoundRoom,badge::RawFlight::Reserve);
            compare=start(now);
            pending=frozen || (record && (compare || channels.more()));
            total=peak=micros()-begin;
            return;
        }
        // One log fragment per available frame. Keep the receiver samples even inside a bore.
        if(record && channels.more()){
            flightAdd(channels.pop(row,seen));
            pending=compare || channels.more();
            return;
        }
        bool done=frozen?scan.collect(relief,sites.get(),panel.count):scan.step(relief);
        uint32_t cost=micros()-begin;
        total+=cost;peak=std::max(peak,cost);
        if(!done)return;
        pending=false;
        if(frozen){
            unsigned contrasts=scan.compare(sites.get(),panel);
            bool used=regions.active()==row.line && (!hasFix || now-lastFix>=12000) &&
                panel.apply(timetable,trip,anchor,now,radioTrack);
            // Compare medians at the same tick. The time spent tracing
            // rays must not appear as movement caused by the observation.
            if(used){
                auto after=railFusion.at(timetable,trip,anchor,row.ms);
                if(after.point.ok)row.chain=lroundf(after.point.chain);
            }
            row.flags=unsigned(used) | (unsigned(panel.comparesBore())<<1) | (unsigned(panel.blackout())<<2);
            row.sigma=1;row.view=panel.count;row.listed=contrasts;row.groups=scan.forecasts;
            uint32_t step=micros()-begin;total+=step-cost;peak=std::max(peak,step);
            row.quality=std::min(127,int(scan.tiles));row.date=total;row.station=peak;row.age=now-row.ms;
            if(record)flightAdd(row);
            Serial.printf("BELIEF SKY sites=%u contrasts=%u bore=%d used=%d before=%ld after=%ld tiles=%u us=%lu peak=%lu\n",
                panel.count,contrasts,panel.comparesBore(),used,long(row.prior),long(row.chain),
                scan.tiles,(unsigned long)total,(unsigned long)peak);
            return;
        }
        scan.pack(row,now-row.ms,total,peak,seen);
        flightAdd(row);
        Serial.printf("RXSHADOW source=%u seen=%u bearings=%u forecast=%u rays=%u/%u/%u tiles=%u us=%lu peak=%lu\n",
            row.flags,seen,scan.n,scan.forecasts,scan.sites[0].valid,scan.sites[1].valid,scan.sites[2].valid,
            scan.tiles,(unsigned long)total,(unsigned long)peak);
    }
};
void shadowTick(uint32_t now){static ShadowTrial trial;trial.tick(now);}
