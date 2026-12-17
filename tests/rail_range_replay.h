// SPDX-License-Identifier: GPL-3.0-only
// Optional private replay in test_europe_badge.cpp. The public train number
// supplies identity. Only the first position and the raw burst reach the model.
#pragma once
#include "../firmware/atlas_pro/src/flight_energy.h"

namespace range_replay {
using ridebook::pixel::RangePanel;
struct Epoch {
    int64_t utc;
    RangePanel pair,all;
};
// Freeze the available orbits at receipt. A later broadcast must never improve
// an earlier forecast in this experiment.
static std::vector<Epoch> decode(const char* path){
    std::ifstream in(path,std::ios::binary);assert(in);
    phone::SignalStream stream;
    constexpr phone::Request request{phone::Locate,0xabcd1234,false,true};
    std::vector<Epoch> epochs;
    while(in.peek()!=EOF){
        phone::SignalFrame f{};uint8_t header[5];
        assert(in.read(reinterpret_cast<char*>(header),5));
        f.at=phone::u32(header);unsigned n=header[4];
        if(!n){
            // The archive stores a full page. Use the same checksum, week,
            // validity and publication rules as ForecastInbox.
            uint8_t meta[9];assert(in.read(reinterpret_cast<char*>(meta),sizeof meta));
            ridebook::pixel::ForecastPage page;page.start=phone::u32(meta);
            auto utc=phone::u32(meta+4);
            for(unsigned i=0;i<meta[8];++i){
                ridebook::pixel::PredictedGps record;
                assert(in.read(reinterpret_cast<char*>(record.bytes),sizeof record.bytes));
                assert(page.add(record,utc));
            }
            assert(page.intact());
            if(page.newerThan(stream.nav.forecast))stream.nav.forecast=page;
            continue;
        }
        assert(n<=sizeof f.bytes && in.read(reinterpret_cast<char*>(f.bytes),n));
        assert(phone::SignalFrame::valid(request,f.bytes,n));
        if(stream.take(f)!=phone::SignalStream::Codes)continue;
        auto e=stream.epoch;
        Epoch sample{e.utcMs,{},{}};
        if(!sample.all.prepare(e,stream.nav))continue;
        // Force just the strongest two usable satellites in the paired arm.
        unsigned original=e.n;
        std::stable_sort(e.rows,e.rows+e.n,[](auto a,auto b){return a.cn>b.cn;});
        for(e.n=2;e.n<=original && !sample.pair.prepare(e,stream.nav);++e.n){}
        assert(sample.pair.n==2);
        epochs.push_back(sample);
    }
    std::sort(epochs.begin(),epochs.end(),[](auto& a,auto& b){return a.utc<b.utc;});
    return epochs;
}
static bool service(const sd::ReceiverEpoch& fix,const char* label,CardTrain& train){
    static MovingSearch index;
    index.reset();auto files=atlas.rideFiles();
    if(!lookup.begin(files) || !index.find(lookup,files,fix,nullptr))return false;
    TrainPage page;unsigned at=0;
    do{
        if(!index.page(lookup,at,page,!at) || !page.n)return false;
        for(unsigned j=0;j<page.n;++j)if(!strcmp(page.trains[j].label,label)){
            train=page.trains[j];return true;
        }
        at+=page.n;
    }while(page.more());
    return false;
}
struct Target {int64_t utc;field::V xy;float sigma;};
struct Score {double energy=0,marker=0;};
static bool evaluate(CardPassage& path,const Target& target,Score& out){
    MapEstimate e;ridebook::PositionDensity law;
    if(!path.position(e,law,uint32_t(target.utc)))return false;
    FlightEnergy score;
    score.start({},e,target.xy,target.sigma,[](float){assert(false);return field::V{};});
    while(!score.step()){}
    if(!(score.row.flags&16))return false;
    out={score.row.x*.01,field::norm(e.pose.p-target.xy)};
    return true;
}
enum Arm {Baseline,Pair,All,Burst,Count};
struct Summary {
    unsigned n=0,better=0;double sum=0;std::vector<double> errors;
    void add(Score s,Score baseline){++n;sum+=s.energy;better+=s.energy<baseline.energy;errors.push_back(s.marker);}
    void report(const char* arm){
        if(!n)return;
        std::sort(errors.begin(),errors.end());
        printf("%s: mean energy %.1f m, median marker error %.1f m",arm,sum/n,(errors[(n-1)/2]+errors[n/2])*.5);
        if(strcmp(arm,"No codes"))printf(", better energy %u/%u",better,n);
        puts("");
    }
};
static int compare(const char* label,const char* wire){
    auto epochs=decode(wire);
    atlas.beginFrame();assert(atlas.open(dem));end();
    static CardPassage path;
    Summary scores[Count],quiet[Count];unsigned directed=0,burst=0,found=0,groups=0;
    int64_t t;int lat,lon;float kmh,radius,degrees;Target target;bool noFix;
    while(std::cin>>t>>lat>>lon>>kmh>>radius>>degrees>>target.utc>>target.xy.x>>target.xy.y>>target.sigma>>noFix){
        float a=degrees*.017453293f;
        sd::ReceiverEpoch fix{lat,lon,t/1000,uint32_t(t),kmh,ridebook::PositionNoise::android(radius),
                              true,uint16_t(t%1000),false,sinf(a),cosf(a)};
        if(!MovingSearch::directed(fix))continue;
        ++directed;assert(target.utc>=t+150000 && target.utc<t+180000);
        auto first=std::lower_bound(epochs.begin(),epochs.end(),t+120000,[](const Epoch& e,int64_t u){return e.utc<u;});
        auto last=first;
        while(last!=epochs.end() && last->utc<t+135000)++last;
        if(first==last)continue;
        ++burst;
        atlas.beginFrame();CardTrain train;
        if(!service(fix,label,train)){end();continue;}
        ++found;
        Score results[Count];bool ok=true;
        for(int arm=0;arm<Count && ok;++arm){
            // Rebuild each arm, including route odds and the motion law.
            path.clear();path.prepare(atlas.rideFiles(),lookup,train,true);
            if(!path.ready()){ok=false;break;}
            path.observe(fix);
            if(arm!=Baseline){
                phone::PhoneFusion link;
                // The first two arms use exactly one epoch. In the burst
                // arm temper subsequent epochs by their actual separation.
                auto stop=arm==Burst?last:first+1;
                for(auto it=first;it!=stop;++it){
                    link.panel=arm==Pair?it->pair:it->all;
                    float gap=it==first?-1.f:(it->utc-(it-1)->utc)*.001f;
                    if(!link.ranges(path,uint32_t(it->utc),gap)){ok=false;break;}
                }
            }
            if(ok)ok=evaluate(path,target,results[arm]);
        }
        end();if(!ok)continue;
        groups+=last-first;
        for(int arm=0;arm<Count;++arm){
            scores[arm].add(results[arm],results[Baseline]);
            if(noFix)quiet[arm].add(results[arm],results[Baseline]);
        }
    }
    auto predicted=std::count_if(epochs.begin(),epochs.end(),[](auto& e){return e.all.predictions>0;});
    printf("Forecast used for at least one satellite in %zu epochs\n",size_t(predicted));
    printf("Available orbits: %zu epochs with orbits, %u moving seeds with a later reference, %u bursts, "
           "%u train matches, %u paired trials, %u burst epochs\n",
           epochs.size(),directed,burst,found,scores[Baseline].n,groups);
    auto report=[](Summary* s){
        s[Baseline].report("No codes");s[Pair].report("Two satellites once");
        s[All].report("All satellites once");s[Burst].report("All satellites for 15 s");
    };
    report(scores);
    printf("Subset with no phone position during the burst: %u\n",quiet[Baseline].n);
    report(quiet);
    return !std::cin.eof() || !scores[Baseline].n;
}
}
