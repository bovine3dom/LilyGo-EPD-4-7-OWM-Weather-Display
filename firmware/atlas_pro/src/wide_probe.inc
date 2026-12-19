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
        unsigned n=0,total=0,worst=0,mode=0;
        float sum=0;
        for(unsigned i=0;i<16 && path.ready();++i){
            badge::MapEstimate pose;
            t=micros();
            bool visible=path.position(pose,*law,fix.ms+3000+100*i,nullptr,false);
            unsigned took=micros()-t;
            if(visible){
                ++n;total+=took;worst=std::max(worst,took);
                mode=law->n;
            }
            delay(1);
        }
        fix.ms+=8000;fix.utc+=8;fix.lat-=164;fix.lon-=70;
        t=micros();path.observe(fix);j.refreshWinner();
        auto update=micros()-t;
        for(unsigned k=0;k<path.branches();++k)sum+=path.probability(k);
        Serial.printf("WIDEBENCH limit=%u warm=%u ok=%u total=%u wanted=%u loaded=%u mass_ppm=%u load_us=%u bytes=%u mounts=%u frames=%u paths=%u mean_us=%u max_us=%u update_us=%u audit=%u lost=%u free=%u largest=%u stack=%u\n",
            limit,warm,unsigned(found && !j.error),unsigned(j.page.total),j.page.requestWidth(),path.branches(),
            unsigned(sum*1000000+.5f),unsigned(load),unsigned(sdTerrain.readBytes-bytes),unsigned(sdTerrain.starts-starts),
            n,mode,n?total/n:0,worst,unsigned(update),audit.pending,audit.lost,ESP.getFreePsram(),ESP.getMaxAllocPsram(),
            unsigned(uxTaskGetStackHighWaterMark(nullptr)));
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
