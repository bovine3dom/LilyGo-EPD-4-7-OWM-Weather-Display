// SPDX-License-Identifier: GPL-3.0-only
// Host capacity experiment. Expand service windows serially, never allocating
// six timetables on the badge. Only the scorer receives a reference position.
#pragma once
#include "../tools/ridebook/route_weight.hpp"
namespace route_bank {
using namespace assist_timing;
using Gate=ridebook::RouteWeight;
constexpr unsigned Width=6;
struct Point {field::V xy;double w;};
struct Conditional {
    std::vector<Point> cloud;
    field::V centre{};
    bool partial=false;
    bool project(CardPassage& path,Time now){
        MapEstimate e;ridebook::PositionDensity law;
        if(!path.position(e,law,uint32_t(now)) || !e.visible())return false;
        centre=e.pose.p;partial=law.partial;
        double sum=0;
        if(!forecastPoints(e,[&](unsigned j,float x){return e.axes.at(j,x).p;},[&](unsigned,float x,float y,float p){
            cloud.push_back({{x,y},p});sum+=p;return true;
        }) || fabs(sum-1)>.00011){cloud.clear();return false;}
        for(auto& p:cloud)p.w/=sum;
        return true;
    }
};
struct Group {
    std::vector<Point> points;
    double weight=0,spread=0,energy=0,rank[2]{};
    void add(const Conditional& c,double w){
        weight+=w;
        for(auto p:c.cloud){p.w*=w;points.push_back(p);}
    }
    void measure(const assist_timing::Target& r,field::V a,field::V b){
        // Preserve the conditional marker of each group's leading service.
        // A change of group odds can change which marker the badge draws.
        for(auto& p:points)p.w/=weight;
        for(unsigned i=0;i<points.size();++i){
            auto& p=points[i];
            energy+=p.w*ridebook::riceMean(field::norm(p.xy-r.xy),r.sigma);
            unsigned j=0;
            for(auto centre:{a,b})rank[j++]+=p.w*range_replay::disk(field::norm(centre-r.xy)/r.sigma,
                                                                    field::norm(p.xy-centre)/r.sigma);
            spread+=p.w*p.w*.88622692545*r.sigma;
            for(unsigned k=0;k<i;++k){auto& q=points[k];
                spread+=p.w*q.w*ridebook::riceMean(field::norm(p.xy-q.xy),1.41421356f*r.sigma);
            }
        }
        energy-=spread;
    }
};
struct Bank {
    unsigned n=0;bool overflow=false,pair=false;
    const CardTrain* trains[Width]{};
    void shortlist(const TrainPage& page){
        for(unsigned j=0;j<page.n;++j){
            bool seen=false;auto& row=page.trains[j];
            for(unsigned k=0;k<n;++k)seen|=TrainPage::sharedWindow(*trains[k],row);
            if(!seen && n==(pair?2:Width)){overflow=true;break;}
            if(!seen)trains[n++]=&row;
        }
    }
    void score(const assist_timing::Target& r,const sd::ReceiverEpoch& fix,const TrainPage& page,
               const Conditional* results){
        // A missing conditional cannot silently change the width of the
        // comparison or promote a later service to the resident pair.
        unsigned split=pair?1:2;
        if(n<=split){puts(" narrow");return;}
        Group head,tail;
        bool partial=page.more() || overflow;
        auto& lead=*trains[0];
        auto gap=[&](unsigned i){return trains[i]->match.score-lead.match.score;};
        for(unsigned i=0;i<n;++i){
            if(results[i].cloud.empty()){puts(" missing");return;}
            partial|=results[i].partial;
            (i<split?head:tail).add(results[i],exp(-gap(i)/600.));
        }
        head.measure(r,results[0].centre,results[split].centre);
        tail.measure(r,results[0].centre,results[split].centre);
        double cross=0;
        for(auto& a:head.points)for(auto& b:tail.points)
            cross+=a.w*b.w*ridebook::riceMean(field::norm(a.xy-b.xy),1.41421356f*r.sigma);
        // ES((1-q)A+qB) = (1-q)ES(A) + q ES(B) - q(1-q)D.
        // D is half the energy distance, including independent receiver noise.
        double gain=cross-head.spread-tail.spread;
        assert(gain>-.1);
        double prior=tail.weight/(head.weight+tail.weight);
        double boundary=tail.weight/(tail.weight+exp(-gap(split)/600.)*head.weight);
        printf(" %d %u %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g",int(partial),n,
            prior,boundary,head.energy,tail.energy,std::max(0.,gain),head.rank[0],tail.rank[0],head.rank[1],tail.rank[1]);
        auto x=page.pairFeatures(fix,page.secondWindow());
        if(!pair)x.x[Gate::Age]=Gate::feature((r.utc-fix.stamp())/1000);
        for(auto v:x.x)printf(" %d",int(v));
        puts("");
    }
};
static int run(int step,bool pair=false){
    assert(step>=30 && step<=86400 && step%15==0);
    // Same extract as automatic discovery. Ignore service labels and the
    // request offset: each cutoff is an independent cold-start experiment.
    char tag;int warmup,offset;unsigned count;
    assert(std::cin>>tag>>warmup>>offset>>count && tag=='A' && count>0);
    std::vector<Leg> legs(count);
    for(auto& l:legs)assert((std::cin>>l.begin>>l.until>>l.source>>l.run>>l.day>>std::quoted(l.label)) && l.begin<l.until);
    Data d;d.read();atlas.beginFrame();assert(atlas.open(dem));end();
    static MovingSearch search;
    static CardPassage path;
    // Count physical file bytes on the same cache history. The extra cost
    // starts when both leading windows have already touched shared pages.
    struct Cost {unsigned origins=0;uint64_t search=0,first=0,extra=0;};
    Cost cost[Width+1];
    printf("Bank %u %d %u\n",pair?2:Width,step,count);
    for(unsigned leg=0;leg<legs.size();++leg){
        auto& l=legs[leg];Time stride=step*1000;
        for(Time cut=(l.begin+stride-1)/stride*stride;cut+30000<l.until;cut+=stride){
            auto f=d.recent(cut);
            if(!f || f->utc<l.begin || !MovingSearch::directed(f->epoch())){printf("NoCourse %u %lld\n",leg,(long long)cut);continue;}
            auto fix=f->epoch();auto refs=blackout_replay::labels(d,cut,l.until);
            TrainPage page;Bank bank;bank.pair=pair;search.reset();
            auto start=atlas.readBytes;
            atlas.beginFrame();auto files=atlas.rideFiles();assert(lookup.begin(files));
            if(search.find(lookup,files,fix,nullptr)){
                assert(search.page(lookup,0,page,true));bank.shortlist(page);
            }
            end();
            std::vector<Conditional> results(refs.size()*Width);
            auto& reads=cost[bank.n];++reads.origins;reads.search+=atlas.readBytes-start;
            for(unsigned i=0;bank.n>=(pair?2u:3u) && i<bank.n;++i){
                auto before=atlas.readBytes;
                path.clear();atlas.beginFrame();path.prepare(atlas.rideFiles(),lookup,*bank.trains[i],true);end();
                (i<2?reads.first:reads.extra)+=atlas.readBytes-before;
                if(!path.ready())continue;
                path.observe(fix);
                for(unsigned j=0;j<refs.size();++j)results[j*Width+i].project(path,refs[j].ref->utc);
            }
            for(unsigned j=0;j<refs.size();++j){
                auto& r=*refs[j].ref;
                printf("Beam %u %lld %d %lld %lld",leg,(long long)cut,int(r.badge),(long long)r.utc,(long long)(r.utc-f->utc));
                bank.score(r,fix,page,&results[j*Width]);
            }
        }
    }
    for(unsigned n=pair?2:3;n<=Width;++n){
        auto& r=cost[n];if(!r.origins)continue;
        fprintf(stderr,"Services %u starts %u mean bytes search %.0f first-two %.0f extra %.0f\n",n,r.origins,
                double(r.search)/r.origins,double(r.first)/r.origins,double(r.extra)/r.origins);
    }
    printf("Finished %u\n",count);return 0;
}
}
