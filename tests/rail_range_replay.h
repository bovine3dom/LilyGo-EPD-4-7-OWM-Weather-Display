// SPDX-License-Identifier: GPL-3.0-only
// Optional private replay in test_europe_badge.cpp. Only the first position
// and the raw burst reach the model. The timed arm also gets a train number.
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
struct Score {double energy=0,rank=0;bool partial=false;};
// Same Gaussian observation disk as score_cloud.radial_rank. Integrate
// the upper half in strips after rotating the x axis towards the marker.
static double disk(double radius,double distance){
    if(distance-radius>=9)return 0;
    if(radius-distance>=9)return 1;
    double limit=std::min(radius,9.),step=3.141592653589793/64,sum=0;
    for(int i=0;i<32;++i){
        double angle=(i+.5)*step,z=limit*sin(angle);
        double x=sqrt(std::max(0.,radius*radius-z*z));
        sum+=step*limit*cos(angle)*exp(-.5*z*z)/sqrt(2*3.141592653589793)*
             (erf((x-distance)/sqrt(2.))+erf((x+distance)/sqrt(2.)));
    }
    return std::clamp(sum,0.,1.);
}
static bool evaluate(const MapEstimate& e,const ridebook::PositionDensity& law,const Target& target,Score& out){
    if(!(target.sigma>0))return false;
    ridebook::EnergyCloud<512> cloud;
    double radius=field::norm(e.pose.p-target.xy)/target.sigma,rank=0,total=0;
    if(!ridebook::energyPoints(law,[&](unsigned i,float x){return e.axes.at(i,x).p;},
        [&](unsigned i,float x){return forecastTracks(e,i,x);},
        [&](unsigned,float x,float y,float p){
            rank+=p*disk(radius,hypot(x-e.pose.p.x,y-e.pose.p.y)/target.sigma);
            total+=p;
            return cloud.add(x,y,p);
        }) || !(total>0))return false;
    auto score=cloud.score(target.xy.x,target.xy.y,target.sigma);
    if(!score.valid())return false;
    out={score.observed,rank/total,law.partial};
    return true;
}
static bool evaluate(CardPassage& path,const Target& target,Score& out){
    MapEstimate e;ridebook::PositionDensity law;
    return path.position(e,law,uint32_t(target.utc)) && evaluate(e,law,target,out);
}
enum Arm {Baseline,Pair,All,Burst,Count};
struct Summary {
    unsigned n=0,inside[4]{};double sum=0;
    void add(Score s){
        ++n;sum+=s.energy;
        constexpr double levels[]={.50,.80,.90,.95};
        for(int i=0;i<4;++i)inside[i]+=s.rank<=levels[i];
    }
    void report(const char* arm){
        if(!n)return;
        printf("%s: %u pairs, mean energy %.2f m, coverage (50/80/90/95)",arm,n,sum/n);
        for(auto k:inside)printf(" %.2f",100.*k/n);
        puts("");
    }
};
// The graph gets neither a service nor a destination. Load the same reachable
// edges for all arms, using only the seed and the forecast horizon.
static int graph(const char* wire){
    auto epochs=decode(wire);
    atlas.beginFrame();assert(atlas.open(dem));end();
    static Network net;
    net.departureNoise(ridebook::departureTrial());
    Summary scores[2][Count]{},quiet[2][Count]{},silent[2]{};
    unsigned seeds=0,bursts=0,missing[2]{},failed=0;
    int64_t t;int lat,lon;float kmh,radius,degrees;Target target;bool noFix;
    while(std::cin>>t>>lat>>lon>>kmh>>radius>>degrees>>target.utc>>target.xy.x>>target.xy.y>>target.sigma>>noFix){
        ++seeds;assert(target.utc>=t+150000 && target.utc<t+180000);
        auto first=std::lower_bound(epochs.begin(),epochs.end(),t+120000,[](const Epoch& e,int64_t u){return e.utc<u;});
        auto last=first;
        while(last!=epochs.end() && last->utc<t+135000)++last;
        bool burst=first!=last;bursts+=burst;
        net.reset();
        float a=degrees*.017453293f,v=kmh/3.6f;
        net.observe({1,RailChart::point(lon,lat),{sinf(a)*v,cosf(a)*v},
                     ridebook::PositionNoise::android(radius),true,v},true,t);
        uint32_t ms=1000+target.utc-t;
        auto project=[&](Score& s){
            MapEstimate e;ridebook::PositionDensity law;
            return e.network(law,net,ms*.001f,"card-track") && evaluate(e,law,target,s);
        };
        bool ready=false;
        while(net.due(ms)){
            atlas.beginFrame();bool loaded=net.refresh(ms,atlas.trackFile());end();
            if(!loaded)break;
            field::Pose probe;ready=net.predict(ms*.001f,probe);
        }
        Score results[Count];bool ok=ready && project(results[Baseline]);
        if(!ok){++missing[burst];continue;}
        if(!burst){silent[results[Baseline].partial].add(results[Baseline]);continue;}
        for(int arm=Pair;arm<Count && ok;++arm){
            // The identical seed, track graph and motion prior survive the reset.
            net.rangeVersion(arm);
            phone::PhoneFusion link;
            auto stop=arm==Burst?last:first+1;
            for(auto it=first;it!=stop;++it){
                link.panel=arm==Pair?it->pair:it->all;
                float gap=it==first?-1.f:(it->utc-(it-1)->utc)*.001f;
                if(!link.graph(net,uint32_t(1000+it->utc-t),gap)){++failed;ok=false;break;}
            }
            if(ok)ok=project(results[arm]);
        }
        if(!ok){++missing[1];continue;}
        bool partial=false;for(auto& r:results)partial|=r.partial;
        for(int arm=0;arm<Count;++arm){
            scores[partial][arm].add(results[arm]);
            if(noFix)quiet[partial][arm].add(results[arm]);
        }
    }
    printf("Age 150–180 s: %u seeds, %u bursts, missing with burst %u (failed update %u), without burst %u\n",
           seeds,bursts,missing[1],failed,missing[0]);
    for(int i=0;i<2;++i){
        puts(i?"Partial in at least one arm:":"Complete:");
        silent[i].report("No usable burst in any arm");
        for(auto s:{scores[i],quiet[i]}){
            if(s==quiet[i])puts("Subset with no phone position during the burst:");
            s[Baseline].report("No codes");s[Pair].report("Two satellites once");
            s[All].report("All satellites once");s[Burst].report("All satellites for 15 s");
        }
    }
    return !std::cin.eof() || !(scores[0][Baseline].n+scores[1][Baseline].n);
}
static int compare(const char* label,const char* wire){
    auto epochs=decode(wire);
    atlas.beginFrame();assert(atlas.open(dem));end();
    static CardPassage path;
    Summary scores[Count],partial[Count],quiet[Count];unsigned directed=0,burst=0,found=0,groups=0;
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
        bool part=false;for(auto& r:results)part|=r.partial;
        for(int arm=0;arm<Count;++arm){
            (part?partial:scores)[arm].add(results[arm]);
            if(noFix && !part)quiet[arm].add(results[arm]);
        }
    }
    auto predicted=std::count_if(epochs.begin(),epochs.end(),[](auto& e){return e.all.predictions>0;});
    printf("Forecast used for at least one satellite in %zu epochs\n",size_t(predicted));
    printf("Available orbits: %zu epochs with orbits, %u moving seeds with a later reference, %u bursts, "
           "%u train matches, %u complete trials, %u burst epochs\n",
           epochs.size(),directed,burst,found,scores[Baseline].n,groups);
    auto report=[](Summary* s){
        s[Baseline].report("No codes");s[Pair].report("Two satellites once");
        s[All].report("All satellites once");s[Burst].report("All satellites for 15 s");
    };
    printf("Age 150–180 s: complete %u, partial %u, missing after match %u\n",
           scores[Baseline].n,partial[Baseline].n,found-scores[Baseline].n-partial[Baseline].n);
    puts("Complete:");report(scores);
    puts("Partial in at least one arm:");report(partial);
    printf("Complete subset with no phone position during the burst: %u\n",quiet[Baseline].n);
    report(quiet);
    return !std::cin.eof() || !scores[Baseline].n;
}
}
