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
    void describe()const{
        printf("Setting %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n",slow,fast,rate,memory,pace,tau,hold);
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
// The same table sets the model and names the output columns.
enum TurnOption : unsigned {Off=1,Mirror=2,Weak=4,Neutral=8,Fade=16,Mix=32,Rolling=64,NoYaw=128,Flip=256};
struct TurnArm {const char* name;unsigned flags;};
static constexpr TurnArm turns[]={
    {"field",Off},{"turn",0},{"mirror",Mirror},{"weak",Weak},{"weak-mirror",Weak|Mirror},
    {"neutral",Neutral},{"fade",Fade},{"fade-mirror",Fade|Mirror},
    {"mix",Mix},{"mix-mirror",Mix|Mirror},{"mix-fade",Mix|Fade},
    {"mix-fade-mirror",Mix|Fade|Mirror},{"mix-neutral",Mix|Neutral}
};
static constexpr TurnArm paired[]={
    {"field",Off},{"turn",0},{"mirror",Mirror},{"rolling",Rolling|NoYaw},{"inverse",Rolling|NoYaw|Flip},
    {"joint",Rolling},{"joint-mirror",Rolling|Mirror},{"neutral",Rolling|NoYaw|Neutral}
};
// Use the same inertial samples, service and GPS prefix at each cutoff.
// The held-out receiver only supplies labels to score().
struct Gyro {
    CardTurn filter;
    std::vector<Turn>::const_iterator next,end;
    unsigned applied=0,skipped=0;
    Time cutoff,latest=0,clock;
    bool mirror,fade,diffuse,rolling,yaw;
    float scale;
    float initial;
    ridebook::PhasePosterior seed[2];
    static constexpr float FadeMs=300000,MotionMs=300000;
    Gyro(const Data& d,Time cut,unsigned flags):next(std::lower_bound(d.turns.begin(),d.turns.end(),cut,
        [](auto& t,Time time){return t.start<time;})),end(d.turns.end()),cutoff(cut),
        clock(cut),mirror(flags&Mirror),fade(flags&Fade),diffuse(flags&Mix),
        rolling(flags&Rolling),yaw(!(flags&NoYaw)),scale(flags&Neutral?0.f:flags&Flip?-1.f:1.f){
        if(flags&Off)next=end;
        if(flags&Weak)filter.model.power*=.1f;
        if(flags&Neutral)filter.model.coupled=0;
        initial=filter.model.power;
        auto& p=binding::cardRide->passage;
        if(diffuse)for(unsigned k=0;k<p.branches();++k){
            auto& b=p.branch(k);auto& j=b.trip.joint;
            if(j.fix==b.anchor.fix.utc)if(auto state=j.find(b.trip.selected))seed[k]=*state;
        }
    }
    // This trial has a fixed service, a GPS prefix and turns only. Keep
    // the prefix as the reference for a change in the train's motion.
    void predict(Time at){
        if(!diffuse || at<=clock)return;
        auto& p=binding::cardRide->passage;
        for(unsigned k=0;k<p.branches();++k){
            auto& b=p.branch(k);auto& j=b.trip.joint;
            for(unsigned i=0;i<j.n;++i)if(ridebook::sameRun(j.runs[i].key,b.trip.selected) &&
                j.runs[i].diffuse(seed[k],(at-clock)/MotionMs))++b.trip.revision;
        }
        clock=at;
    }
    void advance(Time at){
        while(next!=end && next->ready<=at){
            auto& t=*next++;assert(t.start>=cutoff && t.end<=t.ready);
            latest=t.ready;predict(latest);
            auto m=t.measurement;
            if(mirror)m.rightDeg=-m.rightDeg;
            if(fade){
                float age=(t.end-cutoff)/FadeMs;
                filter.model.power=initial/(1+age*age);
            }
            auto& path=binding::cardRide->passage;
            auto result=rolling?filter.motion(path,m,scale*t.rolling,yaw):filter.observe(path,m);
            if(result==CardTurn::Applied)++applied;
            else ++skipped;
        }
        predict(at);
    }
};
static unsigned replay(unsigned index,Leg& l,const Data& d,int step,const std::vector<Setting>& params,const TurnArm* gyro,bool darwin){
    unsigned attempts=0,unseeded=0,empty=0,seeds=0;
    for(Time cut=(l.begin+step-1)/step*step;cut+30000<l.until;cut+=step){
        ++attempts;
        auto history=prefix(d,l.begin,cut);
        if(history.empty()){++unseeded;continue;}
        auto targets=labels(d,cut,l.until);
        if(targets.empty()){++empty;continue;}
        Trial t;t.train=l.train;t.seed=history.front();t.decision=t.seed->delivered;
        ++seeds;
        for(unsigned i=0;i<params.size();++i){
            // Recreate the graph for each setting. A long projection can
            // page in the next tracks. Keep that state local to one trial.
            // Keep the historical turn controls reproducible. The paired
            // replay uses the current service interruption clock in every arm.
            auto model=BranchNoise::clockTrial();
            select(t,-1,{},-1,darwin && i?&timing_trial::arms[i].model:nullptr,gyro==paired?&model:nullptr);
            for(unsigned j=1;j<history.size();++j)deliver(*history[j],history[j]->delivered);
            if(i && !gyro && !darwin)params[i].install(binding::cardRide->passage);
            Gyro sensor(d,cut,gyro?gyro[i].flags:Off);
            for(int h:horizons){
                Time at=cut+h*1000;
                if(at>=l.until)break;
                MapEstimate e;ridebook::PositionDensity law;
                // Always advance on the same clock, including horizons
                // where both receivers lost signal.
                if(gyro){
                    sensor.advance(at);
                    printf("Motion %u %u %lld %d %u %u %lld\n",index,i,(long long)cut,h,
                           sensor.applied,sensor.skipped,(long long)sensor.latest);
                }
                snapshot(e,law,uint32_t(at));
                for(auto& q:targets)if(q.horizon==h){
                    auto& r=*q.ref;
                    if(r.utc!=at){e={};binding::cardPosition(e,law,uint32_t(r.utc));}
                    printf("Gap %u %u %lld %d %u %lld %lld %s",index,i,(long long)cut,h,
                           unsigned(r.badge),(long long)r.utc,(long long)(r.utc-history.back()->utc),phase(history));
                    score(e,r,-1);
                }
            }
        }
    }
    printf("Origins %u %u %u %u %u\n",index,attempts,unseeded,empty,seeds);
    return seeds;
}
static int run(bool darwin=false){
    int step,warmup,mode;unsigned n,count;
    const TurnArm* gyro=nullptr;
    if(darwin){
        assert(std::cin>>step);
        printf("Trial %d D",step);n=std::size(timing_trial::arms);
        for(auto& a:timing_trial::arms)printf(" %s",a.name);
        puts("");
    }else if(std::cin.peek()=='I'){
        char tag,source;assert(std::cin>>tag>>step>>source && std::strchr("MKJR",source));
        gyro=source=='R'?paired:turns;
        printf("Trial %d %c",step,source);n=gyro==paired?std::size(paired):std::size(turns);
        for(unsigned i=0;i<n;++i)printf(" %s",gyro[i].name);
        puts("");
    }else{
        assert(std::cin>>step>>n && n && n<=1024);
        printf("Plan %d %u\n",step,n);
    }
    assert(step>=30 && step<=86400 && step%15==0);
    std::vector<Setting> params(n);
    if(!gyro && !darwin){
        for(auto& x:params){x.read();x.describe();}
        auto& p=params.front();auto field=ridebook::fieldMotion();
        assert(p.slow==field.response.scatter.near && p.fast==field.response.scatter.far &&
               p.rate==field.response.rateSigma && p.memory==field.memory.speed && p.pace==field.memory.pace &&
               p.tau==field.seconds && p.hold==field.dwell.future);
    }
    assert(std::cin>>warmup>>mode>>count && mode==0 && count);
    std::vector<Leg> legs(count);
    for(auto& l:legs){
        assert((std::cin>>l.begin>>l.until>>l.source>>l.run>>l.day>>std::quoted(l.label)) && l.begin<l.until);
        printf("Window %lld %lld\n",(long long)l.begin,(long long)l.until);
    }
    Data d;d.read(false,gyro==paired);assert(!gyro || !d.turns.empty());
    atlas.beginFrame();assert(atlas.open(dem));end();
    binding::sdOnly=binding::replay.running=true;binding::view=View::Rail;
    for(unsigned i=0;i<count;++i){
        auto& l=legs[i];
        atlas.beginFrame();bool found=l.identify(d);end();
        if(found)replay(i,l,d,step*1000,params,gyro,darwin);
        else printf("Absent %u\n",i);
    }
    printf("Finished %u\n",count);
    return 0;
}
}
