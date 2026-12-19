// SPDX-License-Identifier: GPL-3.0-only
// USB-only comparison. The timetable and SD caches are shared. The
// search, observations, clocks, journal and projected law are private.
namespace wideTest {
void run(unsigned limit){
    using Journey=eur::CardJourney;
    using Law=ridebook::PositionDensity;
    using Audit=eur::RouteAudit;
    badge::MapBuf<badge::FlightRow> rows(static_cast<badge::FlightRow*>(ps_malloc(Audit::Slots*sizeof(badge::FlightRow))));
    badge::MapBuf<Law> law(static_cast<Law*>(ps_malloc(sizeof(Law))));
    std::unique_ptr<Journey,DropJourney> ride;
    if(rows && law){
        new(law.get()) Law;
        if(auto p=ps_malloc(sizeof(Journey)))ride.reset(new(p) Journey);
    }
    if(!ride){Serial.println("WIDEBENCH allocation");return;}
    auto& j=*ride;auto& path=j.passage;
#ifdef H752_JOINT_TRIAL
    path.branchNoise(eur::BranchNoise::jointTrial());
#endif
    // The test already holds a second journey when a live ride exists.
    path.serviceBudget(limit,[](size_t bytes){return clockBlock(bytes,bool(cardRide));});
    sdTerrain.invalidate();relief.grid.cached=nullptr;
    for(unsigned warm=0;warm<2;++warm){
        Audit audit;audit.buffer=rows.get();path.audit=&audit;
        j.reset();j.bind(sdTerrain.timetableId());
        // Same moving search as sharedDeparture() in the host checks.
        float course=195*.017453293f;
        eur::sd::ReceiverEpoch fix{5146000,-17300,1797520095,60000,85,40,true,0,false,sinf(course),cosf(course)};
        j.add(fix);
        auto bytes=sdTerrain.readBytes,starts=sdTerrain.starts;
        auto t=micros();sdTerrain.beginFrame();
        bool found=j.tick(fix.ms,sdTerrain.rideFiles());
        sdTerrain.finish(relief);
        auto load=micros()-t;
        struct Times {unsigned n=0,total=0,worst=0;uint32_t hash=2166136261u;};
        Times stats[2];unsigned mode=0;
        float sum=0;
        // Repeat exactly the same epochs. Reverse order on the warm pass.
        // The last tick of pass one differs from the first of pass two.
        for(unsigned pass=0;pass<2;++pass){
            unsigned dual=warm^pass;auto& m=stats[dual];
            path.dispatch=dual?eur::ClockWorker::dispatch:nullptr;
            for(unsigned i=0;i<16 && path.ready();++i){
                badge::MapEstimate pose;
                t=micros();
                bool visible=path.position(pose,*law,fix.ms+3000+100*i,nullptr,false);
                unsigned took=micros()-t;
                if(visible){
                    ++m.n;m.total+=took;m.worst=std::max(m.worst,took);
                    mode=law->n;
                    auto add=[&](float x){
                        uint32_t bits;memcpy(&bits,&x,sizeof bits);
                        m.hash=(m.hash^bits)*16777619u;
                    };
                    add(pose.pose.p.x);add(pose.pose.p.y);add(pose.train.meanSpeed);
                    for(unsigned k=0;k<mode;++k){
                        auto& p=law->paths[k];add(p.mass);
                        for(int j=0;j<=law->N;++j){add(p.x[j]);add(p.law.at(j));}
                    }
                }
                delay(1);
            }
        }
        auto& serial=stats[0];auto& parallel=stats[1];
        // The last pass used the worker on the cold search.
        bool dual=path.dispatch!=nullptr;
        // Time a single scheduling decision separately from the map.
        badge::MapEstimate pose;
        unsigned preview[2]{};
        bool planEqual=false;
        if(path.position(pose,*law,fix.ms+4500,nullptr,false)){
            badge::phone::Decision d;d.gps=100;d.risk=100;
            badge::phone::SearchWindow::Offer offers[2];
            auto dispatch=path.dispatch;
            for(unsigned pass=0;pass<2;++pass){
                unsigned k=pass^warm;
                path.dispatch=k?eur::ClockWorker::dispatch:nullptr;
                t=micros();
                offers[k]=badge::phone::SearchWindow::field().best(path,pose,d,fix.ms+4500,20);
                if(offers[k].reviewed)preview[k]=micros()-t;
            }
            path.dispatch=dispatch;
            auto& a=offers[0];auto& b=offers[1];
            planEqual=a.reviewed && b.reviewed && a.wait==b.wait && a.saving==b.saving &&
                      a.departure==b.departure && a.exit==b.exit;
        }
        fix.ms+=8000;fix.utc+=8;fix.lat-=164;fix.lon-=70;
        t=micros();path.observe(fix);j.refreshWinner();
        auto update=micros()-t;
        for(unsigned k=0;k<path.branches();++k)sum+=path.probability(k);
        Serial.printf("WIDEBENCH limit=%u warm=%u ok=%u total=%u wanted=%u loaded=%u mass_ppm=%u load_us=%u bytes=%u mounts=%u frames=%u paths=%u mean_us=%u max_us=%u update_us=%u audit=%u lost=%u free=%u largest=%u stack=%u seq_us=%u seq_max=%u dual_update=%u equal=%u worker=%u heap=%u plan_us=%u plan_seq_us=%u plan_equal=%u\n",
            limit,warm,unsigned(found && !j.error),unsigned(j.page.total),j.page.requestWidth(),path.branches(),
            unsigned(sum*1000000+.5f),unsigned(load),unsigned(sdTerrain.readBytes-bytes),unsigned(sdTerrain.starts-starts),
            parallel.n,mode,parallel.n?parallel.total/parallel.n:0,parallel.worst,unsigned(update),
            audit.pending,audit.lost,ESP.getFreePsram(),ESP.getMaxAllocPsram(),unsigned(uxTaskGetStackHighWaterMark(nullptr)),
            serial.n?serial.total/serial.n:0,serial.worst,unsigned(dual),
            unsigned(serial.n==16 && parallel.n==16 && serial.hash==parallel.hash),eur::ClockWorker::headroom(),ESP.getFreeHeap(),preview[1],preview[0],unsigned(planEqual));
        path.audit=nullptr;
        if(!sdTerrain.timetableId())break;
        delay(1);
    }
}
}
void wideProbe(unsigned limit){
    if(!ready || !sdOnly || !sdTerrain.timetableId() || testOwns || ecoActive || bench.phase!=badge::Bench::Idle ||
       lowPower || tripped || !rail || replay.active() || ui.occupied() || !screen.isIdle() ||
       h752::supply(battery)!=h752::Supply::Usb || badge::phone::radio::active){
        Serial.println("WIDEBENCH busy");return;
    }
    Serial.printf("WIDEBENCH begin=%u block=%u base=%u free=%u largest=%u\n",limit,unsigned(eur::CardPassage::extraBytes()),
                  unsigned(sizeof(eur::CardJourney)),ESP.getFreePsram(),ESP.getMaxAllocPsram());
    wideTest::run(limit);
    Serial.printf("WIDEBENCH end=%u free=%u largest=%u\n",limit,ESP.getFreePsram(),ESP.getMaxAllocPsram());
}
