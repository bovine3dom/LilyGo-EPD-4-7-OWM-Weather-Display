// SPDX-License-Identifier: GPL-3.0-only
// Run a bank of forecasts from the same observation history. The delivery
// clock stops at the cutoff. The reference receiver only enters score().
#pragma once
namespace blackout_replay {
using namespace assist_timing;
struct Setting {
    float slow,fast,rate,memory,pace,tau,hold;
    void read(){
        assert(std::cin>>slow>>fast>>rate>>memory>>pace>>tau>>hold);
        assert(slow>0 && fast>0 && rate>0 && memory>0 && pace>=memory && tau>0 && hold>=0);
    }
    void install(CardPassage& path)const{
        for(unsigned i=0;i<path.branches();++i){
            auto& engine=path.branch(i).fusion;
            auto n=engine.tuning();
            n.response.scatter.near=slow;n.response.scatter.far=fast;
            n.response.rateSigma=rate;n.memory={memory,pace};
            n.seconds=tau;n.dwell.future=hold;
            engine.reset(n);
        }
    }
};
static constexpr int horizons[]={30,60,120,300,600,1800};
struct Label {const assist_timing::Target* ref;int horizon;};
static std::vector<Label> labels(const Data& d,Time cut,Time until){
    std::vector<Label> out;
    for(int h:horizons){
        Time start=cut+h*1000;
        auto it=std::lower_bound(d.targets.begin(),d.targets.end(),start,[](auto& r,Time at){return r.utc<at;});
        bool used[2]={};
        for(;it!=d.targets.end() && it->utc<std::min(until,start+1000);++it){
            if(used[it->badge])continue;
            used[it->badge]=true;out.push_back({&*it,h});
        }
    }
    return out;
}
// Start with an actual, recent fix. Keep a short history so the speed,
// heading and standing filters see more than a single GPS report.
static std::vector<const Fix*> prefix(const Data& d,Time begin,Time cut){
    std::vector<const Fix*> v;
    for(int offset:{20000,10000,0}){
        Time now=cut-offset;
        auto f=d.recent(now);
        if(f && f->utc>=begin && now-f->utc<10000 && (v.empty() || f->utc>v.back()->utc))v.push_back(f);
    }
    if(!v.empty() && cut-v.back()->utc>=10000)v.clear();
    return v;
}
static const char* phase(const std::vector<const Fix*>& v){
    // Diagnostic strata only. The model always gets the measured velocities.
    auto& a=*v.front();auto& b=*v.back();
    if(!(b.speed>=0))return "unknown";
    if(b.speed<1)return "still";
    if(!(a.speed>=0) || a.utc==b.utc)return "moving";
    float dv=1000*(b.speed-a.speed)/(b.utc-a.utc);
    return dv>.10f?"accelerate":dv<-.10f?"brake":"cruise";
}
static unsigned replay(unsigned index,Leg& l,const Data& d,int step,const std::vector<Setting>& params){
    unsigned attempts=0,unseeded=0,empty=0,seeds=0;
    for(Time cut=(l.begin+step-1)/step*step;cut+30000<l.until;cut+=step){
        ++attempts;
        auto history=prefix(d,l.begin,cut);
        if(history.empty()){++unseeded;continue;}
        auto targets=labels(d,cut,l.until);
        if(targets.empty()){++empty;continue;}
        Trial t;t.train=l.train;t.seed=history.front();t.decision=t.seed->delivered;
        select(t);
        for(unsigned i=1;i<history.size();++i)deliver(*history[i],history[i]->delivered);
        // Freeze graph paging before forking. These trials change the
        // motion law after the last report, never the chosen train or GPS.
        ++seeds;
        auto& path=binding::cardRide->passage;
        for(unsigned i=0;i<params.size();++i){
            params[i].install(path);
            for(auto& q:targets){
                auto& r=*q.ref;
                MapEstimate e;ridebook::PositionDensity law;
                binding::cardPosition(e,law,uint32_t(r.utc));
                printf("Gap %u %u %lld %d %u %lld %lld %s",index,i,(long long)cut,q.horizon,
                       unsigned(r.badge),(long long)r.utc,(long long)(r.utc-history.back()->utc),phase(history));
                score(e,r,-1);
            }
        }
    }
    printf("Origins %u %u %u %u %u\n",index,attempts,unseeded,empty,seeds);
    return seeds;
}
static int run(){
    int step,warmup,mode;unsigned n,count;
    assert(std::cin>>step>>n && step>=30 && step<=86400 && step%15==0 && n && n<=1024);
    std::vector<Setting> params(n);
    for(auto& x:params)x.read();
    assert(std::cin>>warmup>>mode>>count && mode==0 && count);
    std::vector<Leg> legs(count);
    for(auto& l:legs)assert((std::cin>>l.begin>>l.until>>l.source>>l.run>>l.day>>std::quoted(l.label)) && l.begin<l.until);
    Data d;d.read();
    atlas.beginFrame();assert(atlas.open(dem));end();
    binding::sdOnly=binding::replay.running=true;binding::view=View::Rail;
    for(unsigned i=0;i<count;++i){
        auto& l=legs[i];
        atlas.beginFrame();bool found=l.identify(d);end();
        if(found)replay(i,l,d,step*1000,params);
        else printf("Absent %u\n",i);
    }
    return 0;
}
}
