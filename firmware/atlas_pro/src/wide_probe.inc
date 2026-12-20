// SPDX-License-Identifier: GPL-3.0-only
// USB-only comparison. The timetable and SD caches are shared. The
// search, observations, clocks, journal and projected law are private.
namespace wideTest {
// Time an unidentified train on a private copy of the real SD graph.
// Synthetic channels keep the benchmark independent of reception.
void graph(){
    using namespace ridebook::pixel;
    badge::MapBuf<eur::Network> net(static_cast<eur::Network*>(ps_malloc(sizeof(eur::Network))));
    badge::MapBuf<eur::RangeBank> bank(static_cast<eur::RangeBank*>(ps_malloc(sizeof(eur::RangeBank))));
    if(!net || !bank){Serial.println("WIDEBENCH graph allocation");return;}
    new(net.get()) eur::Network;
    new(bank.get()) eur::RangeBank;
    net->departureNoise(ridebook::departureTrial());
    float a=195*.017453293f,v=85/3.6f;
    net->observe({1,eur::RailChart::point(-17300,5146000),{sinf(a)*v,cosf(a)*v},40,true,v});
    field::Pose pose;
    while(net->due(151000)){
        sdTerrain.beginFrame();bool loaded=net->refresh(151000,sdTerrain.trackFile());sdTerrain.finish(relief);
        if(!loaded)break;
        net->predict(151,pose);
        delay(1);
    }
    if(!net->predict(121,pose)){Serial.println("WIDEBENCH graph geometry");return;}
    auto site=ecef(eur::RailChart::latitude(pose.p),eur::RailChart::longitude(pose.p),300);
    RangeObservation rows[8];
    for(unsigned i=0;i<8;++i){
        auto& r=rows[i];
        r.xyz=XYZ{1.5+cos(i),sin(i),1.5+sin(2*i)}*1.e7;
        r.velocity={-1100.,2200.,2000.};r.ura=RangeObservation::Broadcast;
        double range=geometric(site,r.xyz);
        r.m={1000000000000LL-llround(range*1.e9/C),0,15,32,float((r.xyz-site).dot(r.velocity)/range),.5f,i+1};
    }
    for(bool phase:{false,true})for(unsigned n:{0u,2u,8u}){
        if(phase && !n)continue;
        if(phase)for(auto& r:rows)r.m.txNs=Code::NoTow|Code::Wall|(r.m.rawNs()%1000000);
        bank->clear();bank->sync(*net);
        unsigned updates=0,total=0,worst=0,frames=0,us=0;
        if(n)for(unsigned j=0;j<4;++j){
            if(!bank->keep(1797520215000LL+j*1000,121000+j*1000,UINT32_MAX,rows,n))break;
            auto at=micros();if(!bank->graph(*net))break;
            unsigned took=micros()-at;
            total+=took;worst=std::max(worst,took);++updates;delay(1);
        }
        for(unsigned j=0;j<16;++j){
            auto at=micros();if(!net->predict(151+j*.1f,pose))break;
            us+=micros()-at;++frames;delay(1);
        }
        Serial.printf("WIDEBENCH graph n=%u epochs=%u mean_us=%u max_us=%u frames=%u frame_us=%u stack=%u free=%u phase=%d\n",
            n,updates,updates?total/updates:0,worst,frames,frames?us/frames:0,
            unsigned(uxTaskGetStackHighWaterMark(nullptr)),ESP.getFreePsram(),phase);
    }
    // A one-hertz stream used to restart every group at each anchor.
    // Check both the initial compression and the steady-state work.
    unsigned before=bank->graphPasses,folded=0,elapsed=0,advance=0;
    for(unsigned i=0;i<64;++i){
        auto at=micros();
        net->observe({125.f+i,eur::RailChart::point(-17300,5146000),{},15,true,0});
        advance+=micros()-at;
        at=micros();
        for(unsigned j=0;j<4 && bank->graph(*net);++j){}
        elapsed+=micros()-at;
        if(!i)folded=bank->graphPasses-before;
        delay(1);
    }
    Serial.printf("WIDEBENCH forward first=%u repeated=%u pending=%u closed=%u vote_us=%u fix_us=%u stack=%u\n",
                  folded,bank->graphPasses-before-folded,unsigned(bank->graphPending(*net)),unsigned(net->closed.used!=0),
                  elapsed,advance/64,unsigned(uxTaskGetStackHighWaterMark(nullptr)));
}
// During a private query, animate only the actual rider's distribution.
// Include the mount and final commit in the maximum service gap.
struct Slices {
    eur::CardJourney* job;
    uint32_t began,last,clocks=0,worst=0,calls=0,work=0,uart=0;
    void gap(uint32_t t){worst=std::max(worst,uint32_t(t-last));}
    bool pump(){
        auto t=micros();gap(t);++calls;
        if(!clocks && job->phase==eur::CardJourney::Starting)clocks=t-began;
        if(Serial1.available())++uart;
        serviceTimetable();last=micros();work+=last-t;
        return !ui.occupied() && digitalRead(0)!=LOW;
    }
};
void run(unsigned limit,bool sliced){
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
        auto ticks=cadence.samples,frames=cadence.publishes;
#ifdef H752_SEARCH_BENCH
        eur::MotionHours::skipped=0;
#endif
        auto t=micros();sdTerrain.beginFrame();
        static Slices progress;
#ifdef H752_PACK_TRIAL
        if(sdTerrain.probeDir)sdTerrain.service=serviceReceiver;
#endif
        if(sliced){
            progress={&j,t,t};
            sdTerrain.service=[](){return progress.pump();};
        }
        bool found=j.tick(fix.ms,sdTerrain.rideFiles());
        sdTerrain.finish(relief);
        auto load=micros()-t;
        if(sliced){
            progress.gap(t+load);
            Serial.printf("SLICE warm=%u calls=%u worst_us=%u clocks_at_us=%u service_us=%u uart=%u model=%u painted=%u\n",
                          warm,progress.calls,progress.worst,progress.clocks,progress.work,progress.uart,
                          cadence.samples-ticks,cadence.publishes-frames);
            if(!found || ui.occupied())return;
        }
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
#ifdef H752_SEARCH_BENCH
        Serial.printf("WIDEBENCH hours=%u index=%u warm=%u skipped=%u keys=%08X law=%08X\n",
            unsigned(eur::MotionHours::enabled),unsigned(eur::MovingSearch::indexed),warm,
            eur::MotionHours::skipped,j.candidateHash(),parallel.hash);
#endif
#ifdef H752_PACK_TRIAL
        if(sdTerrain.probeDir)Serial.printf("WIDEBENCH checksum packed=%u warm=%u law=%08X hits=%u\n",
            unsigned(bool(*sdTerrain.probeDir)),warm,parallel.hash,sdTerrain.motionHits);
#endif
        path.audit=nullptr;
        if(!sdTerrain.timetableId() || ui.occupied())break;
        delay(1);
    }
}
}
#ifdef H752_PACK_TRIAL
#include "motion_trial.inc"
#endif
void wideProbe(unsigned limit,bool sliced=false,bool pack=false){
    if(!ready || !sdOnly || !sdTerrain.timetableId() || testOwns || ecoActive || bench.phase!=badge::Bench::Idle ||
       lowPower || tripped || !rail || replay.active() || ui.occupied() || !screen.isIdle() ||
       h752::supply(battery)!=h752::Supply::Usb || badge::phone::radio::active){
        Serial.println("WIDEBENCH busy");return;
    }
    Serial.printf("WIDEBENCH begin=%u block=%u base=%u free=%u largest=%u\n",limit,unsigned(eur::CardPassage::extraBytes()),
                  unsigned(sizeof(eur::CardJourney)),ESP.getFreePsram(),ESP.getMaxAllocPsram());
#ifdef H752_SEARCH_BENCH
    if(limit==6 && !sliced && !pack){
        eur::MotionHours::enabled=false;
        eur::MovingSearch::indexed=false;
        wideTest::run(limit,false);
        eur::MovingSearch::indexed=true;
        if(!ui.occupied())wideTest::run(limit,false);
        eur::MotionHours::enabled=true;
        if(ui.occupied()){Serial.println("WIDEBENCH end=interrupted");return;}
    }
#endif
#ifdef H752_PACK_TRIAL
    if(pack)wideTest::comparePacks();
    else
#endif
    if(limit)wideTest::run(limit,sliced);
    else wideTest::graph();
    Serial.printf("WIDEBENCH end=%u free=%u largest=%u\n",limit,ESP.getFreePsram(),ESP.getMaxAllocPsram());
}
