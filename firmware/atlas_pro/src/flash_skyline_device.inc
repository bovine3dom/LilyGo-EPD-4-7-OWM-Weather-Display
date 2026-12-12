// SPDX-License-Identifier: GPL-3.0-only
// Passive receiver experiment. Freeze the sky and all candidate sites before starting the tile walk.
struct ShadowTrial {
    badge::FlashSkyline scan;
    badge::SkyChannels channels;
    badge::FlightRow row;
    uint32_t attempted=0,frameAt=0,total=0,peak=0;
    uint8_t seen=0;
    bool pending=false,compare=false;
    static bool surface(int line,float s){
        auto a=portals.at(line,s);
        return a.kind==ridebook::RailPortals::Open && s-a.lo>=100 && a.hi-s>=100;
    }
    bool start(uint32_t now){
        auto e=positionAt(now);
        auto p=e.pose.p;
        bool located=e.visible || skySurvey.reference(now,p.x,p.y);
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
        row.flags=e.visible?(row.tod<=3000?1:2):3; // recent fix, estimated pose, receiver reference
        row.x=lroundf(p.x);row.y=lroundf(p.y);
        int line=regions.active();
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
           view==View::Endurance || bench.phase!=badge::Bench::Idle ||
           !rideMedia.room(1+badge::SkyChannels::MaxRows+badge::RawFlight::RoundRoom,badge::RawFlight::Reserve)){
            pending=false;return;
        }
        if(pending && now-row.ms>4500){pending=false;return;}
        if(frameAt==lastTick || now-lastTick>=22 || redraw || ui.occupied() || receiverBusy() || Serial1.available())return;
        frameAt=lastTick;
        uint32_t begin=micros();
        if(!pending){
            attempted=now;
            compare=start(now);
            pending=compare || channels.more();
            total=peak=micros()-begin;
            return;
        }
        // One log fragment per available frame. Keep the receiver samples even inside a bore.
        if(channels.more()){
            flightAdd(channels.pop(row,seen));
            pending=compare || channels.more();
            return;
        }
        bool done=scan.step(relief);
        uint32_t cost=micros()-begin;
        total+=cost;peak=std::max(peak,cost);
        if(!done)return;
        pending=false;
        scan.pack(row,now-row.ms,total,peak,seen);
        flightAdd(row);
        Serial.printf("RXSHADOW source=%u seen=%u bearings=%u forecast=%u rays=%u/%u/%u tiles=%u us=%lu peak=%lu\n",
            row.flags,seen,scan.n,scan.forecasts,scan.sites[0].valid,scan.sites[1].valid,scan.sites[2].valid,
            scan.tiles,(unsigned long)total,(unsigned long)peak);
    }
};
void shadowTick(uint32_t now){static ShadowTrial trial;trial.tick(now);}
