// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "flight_mask.hpp"
#include "energy_score.hpp"
#include <map>
#include <tuple>

namespace ridebook::mask {
// Host-only index of dated exposure strips. The immutable bytes belong
// to the caller. The trial uses the same RunPlan for either storage format.
class MeetIndex {
    using Key=std::tuple<int,int,uint32_t>;
    std::map<Key,MeetService> rows;
public:
    bool timed=false;
    bool open(const uint8_t* b,size_t bytes,uint32_t book,uint32_t graph,Maps& maps){
        rows.clear();timed=false;
        if(!b || bytes<16 || std::memcmp(b,"MET",3) || (b[3]!='1' && b[3]!='2') ||
           u32(b+4)!=record_crc(b+8,bytes-8) ||
           u32(b+8)!=book || u32(b+12)!=graph)return false;
        decltype(rows) valid;
        for(size_t at=16;at<bytes;){
            if(bytes-at<8)return false;
            int line=b[at];RunKey k{u16(b+at+1),u32(b+at+3)};unsigned count=b[at+7];at+=8;
            auto tt=maps.table(line);
            unsigned length=count*(b[3]=='2'?8:1);
            if(!count || length>bytes-at || !tt || tt->plan(k).n!=count+1)return false;
            const uint8_t* timing=b[3]=='2'?b+at+count:nullptr;
            if(timing)for(unsigned j=0;j<count;++j){
                auto p=timing+7*j;
                unsigned peak=0;
                for(unsigned z=0;z<13;++z)
                    peak=std::max(peak,unsigned((p[z/2]>>(4*(z%2)))&15));
                if(peak!=unsigned(p[6]>>4))return false;
            }
            if(!valid.emplace(Key{line,k.run,k.date},MeetService{tt->tag,k,b+at,count,timing}).second)return false;
            at+=length;
        }
        rows.swap(valid);timed=b[3]=='2';return true;
    }
    const MeetService* at(int line,RunKey k)const{
        auto i=rows.find({line,k.run,k.date});
        return i==rows.end()?nullptr:&i->second;
    }
};
// Single-factor trials plus a joint candidate. All use the same physical
// support, schedule, previous observations and raw verification epochs.
enum class Sheet {Mapped,Absent,Mixture};
enum class Meetings {Off,Average,Timed};
struct Trial {
    const char* name;
    MotionNoise motion;
    RadioNoise radio;
    Sheet sheet=Sheet::Mapped;
    float gpsScale=1;
    bool trafficHistory=true,signals=false;
    Meetings meetings=Meetings::Off;
    enum Hold {Fixed,Continuous,Cluster} hold=Fixed;
};
constexpr MotionNoise memoryTrial(float speed,float pace,float clearance=1,float noise=.18f){
    MotionNoise n;
    n.memory={speed,pace};n.clearanceScale=clearance;n.fraction=noise;
    return n;
}
constexpr MotionNoise responseTrial(float speed,float scatter,float error,float stand,
                                   float duration=1,float rfSlow=1,float slowMemory=1,float slowScatter=1){
    auto n=memoryTrial(speed,120,1,scatter);
    auto& r=n.response;r.mapError=error;r.standWeight=stand;r.standScale=duration;
    r.speedMemory={slowMemory,1,10};r.scatter={slowScatter,1,10};
    r.reception={rfSlow,1,5};
    return n;
}
constexpr MotionNoise launchTrial(){
    auto n=fieldMotion();
    n.response.platformM=0;
    return n;
}
constexpr MotionNoise clockTrial(float drift,float scale){
    MotionNoise n;
    n.clock.drift=drift;n.clock.platform*=scale;n.clock.event*=scale;
    n.clock.runningFraction*=scale;n.clock.minimum*=scale;n.clock.maximum*=scale;
    return n;
}
inline constexpr Trial trials[]={
    {"default",{},{}},
    {"gps_half",{},{},Sheet::Mapped,.5f},{"gps_double",{},{},Sheet::Mapped,2},
    {"motion_09",{.09f},{}},{"motion_27",{.27f},{}},
    {"memory_15s",{.18f,15},{}},{"memory_135s",{.18f,135},{}},
    {"no_radio",{},{0}},{"power_010",{},{.1f}},{"power_025",{},{.25f}},
    {"power_050",{},{.5f}},{"power_150",{},{1.5f}},
    {"correlation_8s",{},{1,8}},{"correlation_66s",{},{1,66}},
    {"no_speed_sheet",{},{},Sheet::Absent},{"soft_speed_sheet",{},{},Sheet::Mixture},
    {"single_speed",{},{},Sheet::Mapped,1,false},
    {"mapped_signals",{},{},Sheet::Mapped,1,true,true},
    {"opposing_traffic",{},{},Sheet::Mapped,1,true,false,Meetings::Average},
    {"opposing_timing",{},{},Sheet::Mapped,1,true,false,Meetings::Timed},
    {"no_screening",{},{1,22,0}},{"screening_300s",{},{1,22,.12f,300}},
    {"speed_15s",memoryTrial(15,120),{}},{"speed_60s",memoryTrial(60,120),{}},
    {"pace_60s",memoryTrial(30,60),{}},{"pace_240s",memoryTrial(30,240),{}},
    {"clearance_half",memoryTrial(30,120,.5f),{}},{"clearance_double",memoryTrial(30,120,2),{}},
    {"speed_60s_motion_27",memoryTrial(60,120,1,.27f),{}},
    {"elapsed_stand",{},{},Sheet::Mapped,1,true,false,Meetings::Off,Trial::Continuous},
    {"cluster_stand",{},{},Sheet::Mapped,1,true,false,Meetings::Off,Trial::Cluster},
    {"speed_60s_motion_27_stand",memoryTrial(60,120,1,.27f),{},Sheet::Mapped,1,true,false,Meetings::Off,Trial::Cluster},
    {"local_sheet",responseTrial(30,.18f,.01f,0),{}},
    {"stand_filter",responseTrial(30,.18f,0,1),{}},
    {"rf_response",responseTrial(30,.18f,0,0,1,.25f),{}},
    {"joint_motion",responseTrial(60,.27f,.01f,1),{}},
    {"joint_radio",responseTrial(60,.27f,.01f,1,1,.25f),{}},
    {"joint_short_hold",responseTrial(60,.27f,.01f,1,.5f),{}},
    {"joint_long_hold",responseTrial(60,.27f,.01f,1,2),{}},
    {"joint_tight",responseTrial(60,.18f,.01f,1),{}},
    {"joint_wide",responseTrial(60,.36f,.01f,1),{}},
    {"joint_fast_reset",responseTrial(30,.27f,.01f,1),{}},
    {"joint_slow_reset",responseTrial(90,.27f,.01f,1),{}},
    {"joint_selective",responseTrial(60,.27f,.01f,1,1,.25f,1.5f,1.5f),{}},
    {"joint_no_map_error",responseTrial(60,.27f,0,1),{}},
    {"joint_no_hold",responseTrial(60,.27f,.01f,0),{}},
    {"drift_quarter",clockTrial(.25f,1),{}},{"drift_four",clockTrial(4,1),{}},
    {"clock_half",clockTrial(1,.5f),{}},{"clock_double",clockTrial(1,2),{}},
    {"joint_adaptive",responseTrial(90,.36f,.01f,1,1,1,1.f/1.5f,.75f),{}},
    {"joint_wide_slow",responseTrial(90,.36f,.01f,1),{}},
    {"joint_launch",launchTrial(),{}},{"field_motion",fieldMotion(),{}},
    {"joint_wide_no_hold",responseTrial(90,.36f,.01f,0),{}},
    {"joint_wide_no_map_error",responseTrial(90,.36f,0,1),{}}
};
struct EnergyReturn {
    unsigned ms=0,reports=0;
    bool manual=false,sharp=false;
    EnergyScore score[std::size(trials)];
    float markerError[std::size(trials)]{};
};
struct EnergyGroup {
    unsigned starts=0,missed=0,cut=0,unsupported=0;
    std::vector<EnergyReturn> pairs;
};

class Calibration final:public FlightStream {
    struct Origin {
        Seed seed;
        Trail trail;
        Evidence events;
        ServicePace running;
        TrafficHistory traffic;
        int line;
        bool manual,bound;
        float stand=0,cluster=0;
    };
    struct Counts {uint32_t ms;unsigned systems;int listed,seen,good,quality,gl;};
    Origin masks[Replay::H.size()]{},last{};
    std::vector<Counts> reception;
    const RailPortals& portals;
    Maps withoutSpeeds;
    bool external;
    uint32_t origin=0;
    bool useEarlier=false;
    ObservedStand stand,cluster;

    void boundary(bool)override{
        for(unsigned j=0;j<Replay::H.size();++j)if(masks[j].seed.tt){
            ++fixed[j].cut;masks[j]={};}
        last={};reception.clear();stand=cluster={};
    }
    void start(const FlightRow& r,const Seed& s)override{
        reception.clear();origin=r.ms;
        if(!last.seed.tt || last.line!=r.line || !sameRun(last.seed.key,{r.run,r.date}))stand=cluster={};
        if(s.tt){
            stand.observe(r.utc,r.speed*.1f,r.x,r.y);
            cluster.observe(r.utc,r.speed*.1f,r.x,r.y,true);
        }
        // The badge keeps the preceding measurement if a new projection
        // fails on the selected run. Keep its original age, never the
        // position or the clock of the rejected sample. A phone-start
        // test, by contrast, requires that specific phone fix.
        if(external && useEarlier && !s.tt && last.bound && last.line==r.line &&
           (r.flags&3) && sameRun(last.seed.key,{r.run,r.date}) && origin-last.seed.a.at<3600000)return;
        last={};
        // A log saves the displayed service key. Keep provisional guesses
        // in a separate diagnostic group, even after a later confirmation.
        if(!s.tt)return;
        last={s,trail,events,running,traffic,r.line,bool(r.flags&1),bool(r.flags&3),stand.duration(r.utc),cluster.duration(r.utc)};
        if(!last.bound || external)return;
        ++anchors;
        for(unsigned j=0;j<Replay::H.size();++j)if(!masks[j].seed.tt){
            masks[j]=last;++fixed[j].starts;}
    }
    void radio(const FlightRow& r)override{
        if(!last.seed.tt || r.line!=last.line || r.ms-last.seed.a.at>3600000 || r.listed==255)return;
        int gl=r.tod==UINT32_MAX?0:int(r.tod>>8&255);
        reception.push_back({r.ms,r.groups,r.listed,r.signal,r.good,r.quality,gl});
    }
    // This function can only access the frozen origin, elapsed time,
    // map and earlier sky counts. The target coordinates stay outside.
    struct ForecastLaw {PositionDensity density;unsigned reports=0;float logRadio=0;};
    bool predict(ForecastLaw& out,const Timetable& tt,const Origin& o,const Trial& trial,
                 uint32_t elapsed,bool natural)const{
        auto a=o.seed.a;
        RideSession ride;ride.started=true;ride.selected=o.seed.key;
        ride.trail=o.trail;ride.events=o.events;ride.running=o.running;
        if(trial.trafficHistory)ride.traffic=o.traffic;
        // Only vary the noise assigned to *past* position measurements.
        // Every model answers to the same receiver error on the return.
        if(trial.gpsScale!=1){
            float k=trial.gpsScale;
            a.sigma*=k;a.fix.spread*=k;a.crossFix.sigma*=k;a.paceFrom.spread*=k;
            ride.trail.first.spread*=k;ride.trail.last.spread*=k;
            for(unsigned i=0;i<ride.trail.n;++i)ride.trail.points[i].spread*=k;
        }
        auto motion=trial.motion;
        if(trial.hold==Trial::Continuous)motion.observedStand=o.stand;
        if(trial.hold==Trial::Cluster)motion.observedStand=o.cluster;
        if(trial.signals)motion.signals=signals.at(o.line);
        MeetService service{};
        if(trial.meetings!=Meetings::Off)if(auto p=meets.at(o.line,o.seed.key)){
            service=*p;
            if(trial.meetings==Meetings::Average)service.timing=nullptr;
            motion.meets=&service;
        }
        if(natural && trial.radio.power>0){
            RailRadio rf;
            for(auto& c:reception){
                if(c.ms-a.at>=elapsed || c.ms==a.at)continue;
                if(rf.sample(c.ms,o.line,c.systems,c.listed,c.seen,c.good,c.quality,c.gl,trial.radio))
                    RailFusion::condition(tt,ride,a,c.ms,rf,portals,motion);
            }
        }
        RailFusion model(motion);
        uint32_t now=a.at+elapsed;
        auto e=model.at(tt,ride,a,now);
        auto d=model.current(tt,ride,a,now);
        if(!e.point.ok || !d || d->partial || !d->n)return false;
        out.density=*d;out.reports=e.reports;
        if(auto p=ride.joint.find(o.seed.key))out.logRadio=p->gain/600.f;
        return true;
    }
    // A competing hypothesis: this train follows the dated route and
    // calls, but the speed sheet belongs to different track. The trial
    // uses prior odds 1:99 and 2 m/s tolerance for Doppler above the
    // envelope. Both hypotheses also have to explain the sky reports.
    static bool mix(PositionDensity& d,const ForecastLaw& mapped,const ForecastLaw& absent,const Origin& o){
        const auto& a=o.seed.a;
        float cap=o.seed.tt->plan(o.seed.key).ceiling(a.fix.chain);
        float z=std::max(0.f,a.mps-cap)/2;
        float logOdds=.5f*z*z+absent.logRadio-mapped.logRadio-logf(99);
        float w=1/(1+expf(std::clamp(-logOdds,-80.f,80.f)));
        d=mapped.density;d.n=0;d.total=0;
        auto add=[&](const PositionDensity& law,float weight){
            if(weight>0)for(unsigned j=0;j<law.n;++j){
                if(d.n==d.Limit)return false;
                auto& p=d.paths[d.n++];p=law.paths[j];
                p.mass*=weight/law.total;d.total+=p.mass;
            }
            return true;
        };
        return add(mapped.density,1-w) && add(absent.density,w);
    }
    void evaluate(EnergyGroup& group,const Origin& o,const Target& y,bool natural){
        if(y.sigma==255){++group.unsupported;return;}
        EnergyReturn sample;sample.ms=y.ms-o.seed.a.at;sample.manual=o.manual;
        EnergyCloud<512> cloud;
        ForecastLaw mapped,absent;
        auto plain=withoutSpeeds.table(o.line);
        if(!plain || !predict(mapped,*o.seed.tt,o,trials[0],sample.ms,natural) ||
           !predict(absent,*plain,o,trials[0],sample.ms,natural)){++group.unsupported;return;}
        sample.reports=mapped.reports;
        auto baseline=[&](unsigned i){
            sample.score[i]=sample.score[0];sample.markerError[i]=sample.markerError[0];
        };
        for(unsigned i=0;i<std::size(trials);++i){
            auto& t=trials[i];
            if(t.meetings!=Meetings::Off && ((t.meetings==Meetings::Timed && !meets.timed) ||
               !meets.at(o.line,o.seed.key))){baseline(i);continue;}
            // All reception settings give the same forecast with no reports.
            if(!sample.reports && (t.radio.power!=trials[0].radio.power || t.radio.seconds!=trials[0].radio.seconds ||
                    t.radio.screening!=trials[0].radio.screening || t.radio.memory!=trials[0].radio.memory)){
                baseline(i);continue;}
            ForecastLaw other;
            const PositionDensity* law=&other.density;
            if(!i)law=&mapped.density;
            else if(t.sheet==Sheet::Absent)law=&absent.density;
            else if(t.sheet==Sheet::Mixture){
                if(!mix(other.density,mapped,absent,o)){++group.unsupported;return;}
            }else if(!predict(other,*o.seed.tt,o,t,sample.ms,natural)){++group.unsupported;return;}
            if(!cloud.freeze(*law,[&](unsigned,float s){return maps.pose(o.line,s).p;},96)){
                ++group.unsupported;return;}
            sample.score[i]=cloud.score(y.raw.x,y.raw.y,y.sigma);
            if(external){
                float at=law->median();
                auto p=maps.pose(o.line,at).p;
                auto tracks=law->platforms(at);
                if(law->atom(at)>0 && tracks.tracks.count()){
                    auto v=tracks.tracks.point(tracks.median());p={v.east,v.north};
                }
                sample.markerError[i]=field::norm(p-y.raw);
            }
            if(!sample.score[i].valid()){++group.unsupported;return;}
        }
        // Compare intrinsic spreads of the prior and the receiver error
        // law. Count high-information returns, but score every valid pair.
        sample.sharp=sample.score[0].spread>=4*.88622692545f*y.sigma;
        group.pairs.push_back(sample);
    }
    void target(const Target& y)override{
        if(external)return;
        if(last.seed.tt){
            unsigned dt=y.ms-last.seed.a.at;
            if(dt>=10000 && dt<=3600000){
                auto& group=last.bound?gaps:guesses;
                ++group.starts;evaluate(group,last,y,true);
            }
        }
        for(unsigned j=0;j<Replay::H.size();++j){
            auto& w=masks[j];auto& group=fixed[j];
            if(!w.seed.tt)continue;
            unsigned dt=y.utc-w.seed.a.fix.utc;
            if(dt<Replay::H[j])continue;
            if(dt>Replay::H[j]+Slack)++group.missed;
            else evaluate(group,w,y,false);
            w={};
        }
    }
public:
    EnergyGroup fixed[Replay::H.size()],gaps,guesses;
    RailSignals signals;
    MeetIndex meets;
    unsigned anchors=0;
    Calibration(Maps& m,const RailPortals& p,bool externalTargets=false):FlightStream(m),portals(p),
        withoutSpeeds(m.lines,m.book,m.year,m.bytes,false),external(externalTargets){}
    void recorded(bool badge){useEarlier=badge;}
    // An external target is a label, never a new fix. The interval
    // starts at the last attempted observation, including fractions.
    bool reference(unsigned elapsed,field::V xy,int sigma,EnergyReturn& sample){
        if(!external || !last.bound || !elapsed || elapsed>3600000 || sigma<1 || sigma>=255)return false;
        if(origin-last.seed.a.at>3600000-elapsed)return false;
        EnergyGroup g;
        evaluate(g,last,{0,origin+elapsed,xy,-1,sigma},true);
        if(g.pairs.empty())return false;
        sample=g.pairs[0];return true;
    }
};
}
