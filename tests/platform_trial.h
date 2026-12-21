// SPDX-License-Identifier: GPL-3.0-only
// Included inside assist_timing. Start a fresh automatic search at each
// slow cluster. Data::read has already reserved every reference epoch.
// Reproduce the installed 15c6901 control on the current replay engine.
static void priorBoarding(CardJourney& j){
    auto tuning=j.passage.branchNoise();
    tuning.boarding.memoryS=0;
    tuning.boarding.refresh=tuning.boarding.wide=false;
    j.passage.branchNoise(tuning);
}
static unsigned platforms(unsigned index,const Leg& leg,const Data& d,unsigned episode){
    const auto end=d.lower(leg.until);
    auto start=end;
    Time previous=0;
    bool waiting=false;
    for(auto at=d.lower(leg.begin);at!=end;++at){
        if(!waiting){
            if(at->utc-previous>3500)start=end;
            previous=at->utc;
            if(!(at->speed>=0 && at->speed*3.6f<=2)){start=end;continue;}
            if(start==end)start=at;
            waiting=at->utc-start->utc>=20000;
            continue;
        }
        if(!(at->speed>=8))continue;
        // Replay in delivery order up to the first fast observation. The
        // same cutoff and the same withheld targets apply to every arm.
        std::vector<const Fix*> inputs;
        for(auto it=start;it<=at;++it)if(it->delivered<=at->delivered)inputs.push_back(&*it);
        std::stable_sort(inputs.begin(),inputs.end(),[](auto a,auto b){return a->delivered<b->delivered;});
        Time until=std::min(leg.until,at->utc+600001);
        for(bool previousModel:{false,true}){
            auto arm=previousModel?"prior-boarding":"all";
            auto test=production(arm);
            binding::cardRide.reset();binding::cardNet.reset();binding::hasFix=false;
            binding::awayFromGraph=binding::awayFromTable=false;binding::receiverCentre={};
            assert(binding::allocateJourney());auto& j=*binding::cardRide;j.bind(atlas.timetableId());
            test.apply(j);
            if(previousModel)priorBoarding(j);
            for(auto f:inputs){
                test.configureFan();deliver(*f,f->delivered);
                printf("Received %s %u %lld %lld\n",arm,episode,(long long)f->delivered,(long long)f->utc);
            }
            assert(!j.manual && !j.connection.active);
            unsigned targets=0;
            for(auto& r:d.targets)if(!r.badge && r.utc>at->delivered && r.utc<until){
                test.configureFan();MapEstimate e;ridebook::PositionDensity law;
                snapshot(e,law,uint32_t(r.utc));
                printf("Recorded %s %u %lld %lld",arm,episode,(long long)r.utc,(long long)(r.utc-at->utc));
                score(e,r,-1);++targets;
            }
            printf("Platform %s %u %u %lld %lld %zu %u %u %u %u\n",arm,episode,index,(long long)start->utc,
                   (long long)at->utc,inputs.size(),j.visits(),j.page.total,j.passage.branches(),targets);
        }
        ++episode;start=end;waiting=false;
    }
    return episode;
}
