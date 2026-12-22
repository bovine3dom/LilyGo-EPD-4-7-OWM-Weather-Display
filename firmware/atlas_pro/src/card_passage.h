// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"
#include "clock_workers.h"
#include <array>
#include <cstdlib>
#include <memory>
#include "card_chart.h"
#include "card_network.h"
#include "card_context.h"
#include "ride_fix.h"
#include "rail_display.h"
#include "world_zones.h"
#include "../../../tools/ridebook/route_profile.hpp"
#include "../../../tools/ridebook/position_factor.hpp"
#include "../../../tools/ridebook/rail_view.hpp"

namespace badge::card {
// Log odds of the first window relative to one peer. A peer can
// change either the service or the alignment of the same dated train.
struct BranchNoise {
    float stationSeconds=600,passagePower=1;
    float positionPower=1,radioPower=1,skyPower=1;
    float strip=40,scale=30,decorrelation=12,coldPower=.5f;
    ridebook::AlignmentNoise alignment;
    float newSegment=.01f;
    // A precise fix can resolve position on a shared track much more
    // strongly than it resolves the identity of the service on that track.
    float serviceFixPower=1;
    ridebook::Disruption disruption{};
    ridebook::SharedPace pace{};
    bool conditionalTracks=false;
    ridebook::BoardingNoise boarding{};
    static constexpr BranchNoise jointTrial(){
        BranchNoise n;
        n.disruption={.08f,1200,.5f,90,1};
        n.pace={.4f};n.conditionalTracks=true;
        return n;
    }
    static constexpr BranchNoise clockTrial(){
        auto n=jointTrial();
        n.disruption.episodes=ridebook::serviceCycle;
        return n;
    }
};
class RouteOdds {
    float logOdds=0,initial=.5f;
    int64_t last=0;
public:
    void start(float first){initial=first;logOdds=std::log(first/(1-first));last=0;}
    // Alternative curves describe entire legs. A later section can
    // follow either survey, even when the previous section was certain.
    // Apply this transition once per new measurement, never per frame.
    void segment(float seconds,const BranchNoise& model){
        if(!(seconds>0 && model.newSegment>0 && model.alignment.memoryS>0))return;
        float k=model.newSegment*-expm1f(-seconds/model.alignment.memoryS);
        float a=(1-k)*primary()+k*initial,b=(1-k)*probability(1)+k*(1-initial);
        logOdds=logf(a)-logf(b);
    }
    // Preserve the likelihood history even when either displayed mass
    // rounds to zero. Opposite observations must recover the same odds.
    float probability(unsigned slot)const{
        float x=expf(-fabsf(logOdds));
        return ((logOdds<0)==bool(slot)?1:x)/(1+x);
    }
    float primary()const{return probability(0);}
    void redraw(float first,float other){logOdds=logf(first)-logf(other);}
    float logRatio()const{return logOdds;}
    void updateLogOdds(float delta){if(std::isfinite(delta))logOdds+=delta;}
    void launch(const CardTrain& first,const CardTrain& second,const BranchNoise& model,int64_t utc){
        // Moving search stores -600 log(likelihood). Station costs have
        // units of seconds. The latter use a Laplace error scale.
        float scale=first.moving?model.passagePower/600.f:1/model.stationSeconds;
        logOdds=0;updateLogOdds((float(second.match.score)-first.match.score)*scale);
        last=utc;
    }
    // A wide strip covers adjacent tracks and map error. Beyond the strip
    // a heavy tail lets a later fix undo a wrong turn.
    static float cold(float distance,float sigma,const BranchNoise& model){
        float e=std::max(0.f,distance-model.strip);
        return -std::log1p(e*e/(model.scale*model.scale+sigma*sigma));
    }
    void observe(int64_t utc,float first,float other,float sigma,const BranchNoise& model={}){
        if(utc<=last || !(first>=0 && other>=0 && sigma>=0))return;
        float evidence=cold(first,sigma,model)-cold(other,sigma,model);
        if(!evidence)return;
        float weight=last?std::min(model.coldPower,float(utc-last)/model.decorrelation):model.coldPower;
        updateLogOdds(model.positionPower*weight*evidence);
        last=utc;
    }
};

// A bounded, resident view of a selected run. Each physical alignment has
// its own distance coordinate. RailFusion owns all timing and motion.
class CardPassage {
    friend class CardTurn;
    // Retain every call that fits the service clock, including short
    // suburban legs. Keep the vertex and alternative-path budgets fixed.
    static constexpr unsigned Legs=ridebook::Timetable::MaxStations-1,Vertices=4097;
public:
    static constexpr unsigned Limit=MapAxes::Services;
    static_assert(Limit<=TrainPage::Limit && Limit<=16); // search mask
    RouteAudit* audit=nullptr;
    ClockBatch::Dispatch dispatch=nullptr;
    struct Branch {
        sd::RouteProfile profile;
        ContextWindow context;
        ridebook::Timetable tt;
        ridebook::RideSession trip;
        ridebook::TrafficHistory pending;
        ridebook::RailFusion fusion;
        ridebook::TunnelAnchor anchor{};
        sd::CurveLeg legs[Legs];
        sd::CurveVertex points[Vertices];
        ridebook::RunPlan plan()const{return tt.plan(trip.selected);}
        ridebook::RailQuery query(uint32_t now){return fusion.query(tt,trip,anchor,now);}
        void start(ridebook::RunKey key,bool trafficTrial,const ridebook::DarwinPrior* running=nullptr){
            // Reinitialise the session directly in PSRAM, off the UI task stack.
            trip.~RideSession();new(&trip) ridebook::RideSession();
            trip.pin(key);anchor={};pending={};
            auto noise=ridebook::fieldMotion();noise.darwin=running;
            noise.meets=context.traffic();
            if(trafficTrial)noise.dwell={}; // Compare the original crossing-only trial.
            fusion.reset(noise);
        }
    };
private:
    // CurveLeg verifies its owner and epoch. Opening a second table
    // must keep the first table, call strings and local vertices alive.
    struct Service {
        sd::RouteCard route;
        CardTrain train;
        unsigned first=0;
        ridebook::DatedCall calls[Legs+1];
        StopName stops[Legs+1];
    };
    // Two windows are always available. Grow in single, stable blocks:
    // legs, calls and platform tables contain pointers into their owner.
    struct Extra { Branch path;Service table; };
    struct Release {void operator()(Extra* p)const{p->~Extra();std::free(p);}};
    using Allocate=void* (*)(size_t);
    struct Windows {
        Branch base[2];
        Service data[2];
        std::unique_ptr<Extra,Release> extra[Limit-2];
        Branch& operator[](unsigned k){return k<2?base[k]:extra[k-2]->path;}
        const Branch& operator[](unsigned k)const{return k<2?base[k]:extra[k-2]->path;}
        Service& table(unsigned k){return k<2?data[k]:extra[k-2]->table;}
        const Service& table(unsigned k)const{return k<2?data[k]:extra[k-2]->table;}
        bool reserve(unsigned k,Allocate allocate){
            if(k<2 || extra[k-2])return true;
            auto p=allocate(sizeof(Extra));if(!p)return false;
            extra[k-2].reset(new(p) Extra);return true;
        }
        void release(unsigned keep){
            for(unsigned k=std::max(keep,2u);k<Limit;++k)extra[k-2].reset();
        }
    } paths;
    Allocate allocate=std::malloc;
    unsigned budget=2;
    using Comparisons=std::array<RouteOdds,Limit>;
    ContextCard context;
    sd::RouteProfile::Scratch scratch;
    BranchNoise model;
    const ridebook::DarwinPrior* runningPrior=nullptr;
    ridebook::AlignmentOdds alignment;
    // The local graph is shared, but its odds are conditional on each
    // service. Another service can fit a fix on a different railway.
    std::array<ridebook::AlignmentOdds,Limit> track{};
    bool separate()const{return distinct && model.conditionalTracks;}
    ridebook::PositionDensity localLaw; // scratch in PSRAM, off the UI task stack
    bool distinct=false,omitted=false;
    const Service& service(unsigned k)const{return paths.table(distinct?k:0);}
    // Each log ratio refers to the same slot zero. Normalise together
    // only at a query. A tiny branch can recover from later evidence.
    Comparisons odds;
    float platform=0;
    // A cached fix can land between two surveys. Keep only the contiguous
    // suffix of badge counts and sky profiles. Any other observation
    // changes the trip revision and closes the suffix. Each resident
    // branch has one pinned RunTiming. All storage lives in PSRAM.
    struct ReceptionLag {
        static constexpr unsigned Block=96*rail_limits::history;
        struct Snapshot {
            struct State {
                ridebook::RunTiming run;
                ridebook::ViewHistory views;
                uint32_t fix=0,at=0;
                unsigned n=0;
            } state[Limit];
            Comparisons odds;
        } prior[2];
        ridebook::RadioSample reports[2*Block];
        static constexpr unsigned Views=8*rail_limits::history;
        ridebook::RailView::Field panels[Views][Limit];
        uint32_t request[Views]{};
        uint8_t view[2*Block]; // zero for counts, otherwise panel index + 1
        unsigned n=0,next=0;
        void trim(unsigned skip){
            n-=skip;
            std::memmove(reports,reports+skip,n*sizeof(*reports));
            std::memmove(view,view+skip,n*sizeof(*view));
        }
        uint32_t revision[Limit]{};
    } lag;
    unsigned count=0,version=0;
    int64_t last=0,lastCold=0;
    uint32_t lastAt=0;
    static constexpr unsigned History=96;
    // Signed receiver stamps distinguish simultaneous independent fixes.
    int64_t measured[History]{};
    unsigned cursor=0;
    int64_t zoneCheck=0;
    float logWeight(unsigned i)const{return i?-odds[i].logRatio():0;}
    unsigned preferred()const{
        unsigned best=0;
        for(unsigned i=1;i<count;++i){
            bool a=paths[best].anchor.fix.utc,b=paths[i].anchor.fix.utc;
            if(a!=b?b:logWeight(i)>logWeight(best))best=i;
        }
        return best;
    }
    using Weights=std::array<float,Limit>;
    Weights weights()const{
        Weights w{};
        if(count<=1){w[0]=count;return w;}
        if(count==2){w[0]=odds[1].primary();w[1]=odds[1].probability(1);return w;}
        float peak=0,sum=0;
        for(unsigned i=1;i<count;++i)peak=std::max(peak,logWeight(i));
        for(unsigned i=0;i<count;++i)sum+=(w[i]=expf(logWeight(i)-peak));
        for(unsigned i=0;i<count;++i)w[i]/=sum;
        return w;
    }
    // Moving discovery has its own continuation model. A pinned service
    // can only change alignment. Keep the pre-transition odds for the log.
    bool boardingSearch()const{
        return distinct && model.boarding.memoryS>0 && !service(0).train.moving;
    }
    bool boarding(const sd::ReceiverEpoch& fix,float elapsed,Weights& before){
        if(!boardingSearch())return false;
        auto mass=weights();
        bool changed=model.boarding.predict(mass,count,platform,elapsed);
        if(changed)for(unsigned i=1;i<count;++i){
            before[i]=odds[i].logRatio();
            odds[i].redraw(mass[0],mass[i]);
        }
        platform=0;
        for(unsigned i=0;i<count;++i){
            auto& at=service(i).train.here;
            if(!at.mapped())continue;
            float x=(fix.lon-at.lon)*1.1132f*cosf(fix.lat*1.745329252e-7f);
            float y=(fix.lat-at.lat)*1.1132f;
            platform+=model.boarding.exposure(x*x+y*y,fix.sigmaM,fix.kmh/3.6f,fix.uncertainty);
        }
        platform/=count;
        return changed;
    }
    // P(route i) = P(service i) P(retained geometry | i). The remaining
    // mass has a common local rail law. Normalise in log space so even
    // a very unlikely available geometry retains its conditional shape.
    Weights planned(unsigned available)const{
        Weights w{};
        float peak=-INFINITY,total=0;
        for(unsigned i=0;i<count;++i)if(available&(1u<<i)){
            float x=track[i].stamp?track[i].logOdds:0;
            w[i]=logWeight(i)-(track[i].stamp?std::max(0.f,x)+log1pf(expf(-fabsf(x))):0);
            peak=std::max(peak,w[i]);
        }
        for(unsigned i=0;i<count;++i)if(available&(1u<<i))total+=(w[i]=expf(w[i]-peak));
        if(total>0)for(unsigned i=0;i<count;++i)w[i]/=total;
        return w;
    }
    float trackMass(bool local)const{
        if(!separate())return alignment.probability(local);
        auto w=weights();float mass=0;
        for(unsigned i=0;i<count;++i)mass+=w[i]*track[i].probability(local);
        return std::clamp(mass,0.f,1.f);
    }
    // Mean likelihood of the clocks which can explain this measurement.
    // Work in log space even when all of their displayed weights round to zero.
    float logMean(const Weights& gains)const{
        float base=-INFINITY;
        for(unsigned i=0;i<count;++i)if(std::isfinite(gains[i]))base=std::max(base,logWeight(i));
        if(!std::isfinite(base))return NAN;
        float peak=-INFINITY;
        for(unsigned i=0;i<count;++i)if(std::isfinite(gains[i]))
            peak=std::max(peak,logWeight(i)-base+gains[i]);
        float prior=0,post=0;
        for(unsigned i=0;i<count;++i)if(std::isfinite(gains[i])){
            float w=logWeight(i)-base;
            prior+=expf(w);post+=expf(w+gains[i]-peak);
        }
        return peak+logf(post/prior);
    }
    // Preserve the combined probability of clocks with missing support.
    // Compare the remaining clocks even if slot zero lacks an observation.
    void fillMissing(Weights& logs)const{
        for(unsigned i=0;i<count;++i)if(!std::isfinite(logs[i])){
            float neutral=logMean(logs);
            if(!std::isfinite(neutral))neutral=0;
            for(;i<count;++i)if(!std::isfinite(logs[i]))logs[i]=neutral;
            return;
        }
    }
    bool covers(const CardTrain& t,unsigned k=0)const{
        auto& s=service(k);auto& call=s.train.match.at;auto& calls=s.calls;auto n=paths[k].tt.stations;
        if(k>=count || s.train.source!=t.source || !sd::same(call.key,t.match.at.key) || t.match.at.seq<s.first)return false;
        unsigned i=t.match.at.seq-s.first;
        if(i+1==n && s.first+n==t.run.count && calls[i].arrival==t.here.utc)return true;
        // Refill near the last retained call. Keep the existing observation
        // history while the next few calls still fit in this window.
        return i+1<n && (!i || i+2<n || s.first+n==t.run.count) && calls[i].departure==t.departure;
    }
    ridebook::PositionNoise handset{},onboard=ridebook::PositionNoise::onboard();
    struct Evidence {float nearest=NAN,logMass=NAN,position=NAN,lag=NAN;};
    // Factor the same GPS marginal into track and timing terms. If
    // timings share a cause, average their conditional likelihoods under
    // the track-conditioned prior. The mixture preserves total evidence
    // and the full effect of track geometry. It only changes service odds.
    void shareTiming(Evidence* obs,const ridebook::PositionFactor& factor,float p)const{
        Weights geometry,full,position;
        geometry.fill(NAN);full.fill(NAN);position.fill(NAN);
        if(model.pace.lateS){
            auto w=weights();float stress=0;
            for(unsigned i=0;i<count;++i)stress+=w[i]*model.pace.reliance(obs[i].lag);
            p*=stress;
        }
        for(unsigned i=0;i<count;++i){
            auto& e=obs[i];
            if(!std::isfinite(e.logMass) || !std::isfinite(e.nearest))continue;
            geometry[i]=factor.weight*logf(factor.likelihood(e.nearest*e.nearest));
            full[i]=e.logMass;position[i]=e.position;
        }
        float common=logMean(geometry);
        if(!std::isfinite(common))return;
        float joint=logMean(full)-common,spatial=audit?logMean(position)-common:NAN;
        for(unsigned i=0;i<count;++i){
            auto& e=obs[i];
            e.logMass=model.pace.mix(p,e.logMass,geometry[i]+joint);
            if(audit)e.position=model.pace.mix(p,e.position,geometry[i]+spatial);
        }
    }
    // A cold clock has a route but no motion grid at the observation time.
    // Compare the integrated clocks with one another using their full law.
    // Use the common track-distance likelihood only *between* this group
    // and cold clocks, once per observation. This cancels the group scale.
    Weights mixedFix(const Evidence* obs,const sd::ReceiverEpoch& fix,const BranchNoise& model){
        Weights cell,distance,group;
        cell.fill(NAN);distance.fill(NAN);group.fill(NAN);
        bool hasCold=false;
        float power=lastCold?std::clamp(float(fix.utc-lastCold)/model.decorrelation,0.f,model.coldPower):model.coldPower;
        for(unsigned i=0;i<count;++i){
            auto& e=obs[i];
            if(std::isfinite(e.nearest))
                distance[i]=model.positionPower*power*RouteOdds::cold(e.nearest,fix.sigmaM,model);
            if(std::isfinite(e.logMass)){
                cell[i]=model.positionPower*e.logMass;
                group[i]=distance[i];
            }else if(std::isfinite(distance[i]))hasCold=true;
        }
        if(hasCold){
            float common=logMean(group),full=logMean(cell);
            float offset=std::isfinite(full)?(std::isfinite(common)?common:0)-full:0;
            float separate=std::isfinite(common)?0:logMean(distance);
            for(unsigned i=0;i<count;++i){
                if(std::isfinite(cell[i]))cell[i]+=offset;
                else cell[i]=distance[i]-separate;
            }
            if(power>0)lastCold=fix.utc;
        }
        fillMissing(cell);
        return cell;
    }
    using Log=RouteAudit;
    unsigned peers()const{return std::max(count,2u);}
    float ratio(unsigned i)const{return count>1?odds[i].logRatio():0;}
    float localRatio()const{
        if(!separate())return alignment.stamp?alignment.logOdds:NAN;
        float a=trackMass(true),b=trackMass(false);
        return a>0 && b>0?logf(a)-logf(b):NAN;
    }
    // Priors and changes in natural log odds. Reading this journal must
    // never require a second application of an observation.
    void report(unsigned i,Log::Source source,Log::Stamp stamp,float before,float first=NAN,float second=NAN,
                uint8_t flags=0,float transition=NAN,float position=NAN,float local=NAN,unsigned samples=0)const{
        if(!audit || !count)return;
        if(!std::isfinite(transition))transition=before;
        uint8_t state=flags|std::min(count,2u)|(distinct?Log::Competing:0)|(incomplete()?Log::Partial:0);
        audit->evidence(source,stamp,state,{version,stamp.tick,stamp.request,before,transition,ratio(i),
                        first,second,position,local,localRatio()},samples,count>2?(count<<4)|i:0);
    }
    // Split a motion cell at the actual bends in the retained railway.
    // The cell is uniform in route distance, including on a curved leg.
    float cellMean(unsigned index,const ridebook::PositionFactor& factor,field::V raw,float east,
                   float low,float high,ridebook::CourseNoise::Law course,float alongScale=1)const{
        auto& b=paths[index];auto anchors=b.tt.anchors;
        float lastChain=anchors[b.tt.stations-1].chain;
        auto point=[&](float at){
            auto pose=trace({int(index),1,0},at);
            auto v=pose.p-raw;v.x*=east;pose.d.x*=east;
            float norm=field::norm(pose.d);
            auto direction=course.ratio(pose.d.x,pose.d.y,norm);
            if(alongScale==1 || !norm)return direction*factor.likelihood(field::dot(v,v));
            float along=field::dot(v,pose.d)*alongScale/norm;
            float across=(v.x*pose.d.y-v.y*pose.d.x)/norm;
            return direction*factor.likelihood(across*across+along*along);
        };
        // Atoms and the parts of a back-projection outside the window
        // have a single location, as in trace().
        if(high<=low || high<=0 || low>=lastChain)return point(low);
        float sum=0,length=0;
        auto add=[&](float cm,float likelihood){sum+=cm*likelihood;length+=cm;};
        if(low<0)add(-100*low,point(0));
        if(high>lastChain)add(100*(high-lastChain),point(lastChain));
        for(unsigned j=0;j+1<b.tt.stations && anchors[j].chain<high;++j){
            if(anchors[j+1].chain<=low)continue;
            auto& leg=b.legs[j];
            auto cm=[&](float s)->uint32_t{
                if(s<=anchors[j].chain)return 0u;
                if(s>=anchors[j+1].chain)return leg.lengthCm();
                return std::min(leg.lengthCm(),uint32_t(100*(s-anchors[j].chain)+.5f));
            };
            auto start=cm(low),end=cm(high);if(end<=start)continue;
            auto first=leg.chord(start),last=leg.chord(end);
            if(!first || !last)return NAN;
            for(auto p=first;p<=last;++p){
                auto a=std::max(leg.startCm()+start,p[0].cm);
                auto z=std::min(leg.startCm()+end,p[1].cm);
                if(z<=a)continue;
                auto origin=RailChart::fine(p[0].x,p[0].y);
                auto v=origin-raw,d=RailChart::fine(p[1].x,p[1].y)-origin;
                v.x*=east;d.x*=east;
                float norm=field::norm(d);
                if(!norm){add(z-a,factor.likelihood(field::dot(v,v)));continue;}
                float along=field::dot(v,d)/norm,across=(v.x*d.y-v.y*d.x)/norm;
                float scale=norm/(p[1].cm-p[0].cm);
                auto offset=[&](uint32_t at){return alongScale*(along+scale*(at-p[0].cm));};
                // Integrate course and position on the same chord. A
                // course difference would reuse these velocity samples.
                add(z-a,course.ratio(d.x,d.y,norm)*factor.chord(offset(a),offset(z),across));
            }
        }
        return length?sum/length:point(low);
    }
    // A later anchor already owns the trip clock. Reweight its trajectories
    // at the observation time instead of submitting another station event.
    // Inside the current bank we can query that time directly. Before its
    // anchor, integrate backward displacement along each railway with growing
    // along-track variance. A lateral discrepancy still tests the route.
    Evidence delayed(unsigned index,const sd::ReceiverEpoch& fix,float power,float gap=INFINITY){
        auto& b=paths[index];auto anchor=ridebook::measuredAnchor(b.tt,b.trip,b.anchor,fix.ms);
        if(!anchor.fix.utc && !b.trip.fromCall())return update(index,fix,power,gap);
        auto noise=positionNoise(fix.phone).forGap(gap).forMotion(fix.uncertainty);
        auto& h=b.trip.hint;
        auto origin=anchor.fix.utc?anchor.at:h.at+uint32_t(int64_t(h.observed)*1000-h.utcMs);
        auto at=int32_t(fix.ms-origin)<0?origin:fix.ms;
        auto q=b.query(at);auto speeds=b.fusion.velocities();
        if(!q.valid() || !speeds)return {};
        float lag=(at-fix.ms)*.001f;
        auto raw=RailChart::point(fix.lon,fix.lat);
        float east=cosf(fix.lat*1.745329252e-7f)/.680720869f;
        ridebook::PositionFactor factor(fix.sigmaM,power,noise);
        auto course=noise.course.observe(fix.courseEast,fix.courseNorth,fix.kmh/3.6f);
        float velocity=fix.kmh/3.6f;
        auto average=[&](float low,float high,unsigned phase,int cell){
            auto travel=factor.previous(speeds->moment(phase,cell),lag,velocity);
            float scale=sqrtf(factor.variance/(factor.variance+travel.variance));
            return travel.weight*scale*cellMean(index,factor,raw,east,low-travel.mean,high-travel.mean,course,scale);
        };
        // A late speed also affects travel to the measurement epoch.
        // Measure the position-only marginal on the unchanged prior.
        float spatial=NAN;
        if(audit && count>=2 && velocity>=0){
            velocity=NAN;
            if(factor.cells(*q.density,b.trip.selected,average))spatial=logf(factor.marginal);
            velocity=fix.kmh/3.6f;
        }
        if(!factor.cells(*q.density,b.trip.selected,average))return {};
        factor.apply(b.trip,anchor.fix.utc,at);
        float mass=logf(factor.marginal);
        return {NAN,mass,velocity>=0?spatial:mass};
    }
    Evidence update(unsigned index,const sd::ReceiverEpoch& fix,float power,float gap,float previousPlatform=0){
        auto& b=paths[index];auto n=b.tt.stations;
        // A broad position can leave the old cells in use. Retain the
        // speed for the next re-grid. Keep this epoch out of its own prior.
        auto raw=RailChart::point(fix.lon,fix.lat);
        b.pending.observe(uint32_t(fix.utc),fix.kmh/3.6f,raw.x,raw.y,fix.sigmaM,{},fix.uncertainty);
        auto& route=paths.table(distinct?index:0).route;
        auto offline=[](uint32_t,uint8_t*){return false;};
        sd::CurvePosition xy{fix.lat*10,fix.lon*10};
        unsigned strip=unsigned(std::clamp(3*fix.sigmaM,45.f,100.f));
        struct Crossing {float chain,distance;};
        Crossing hits[Legs];unsigned nh=0;
        float nearest=INFINITY,unresolved=INFINITY;
        for(unsigned i=0;i+1<n;++i){
            auto& leg=b.legs[i];sd::LocatedFix p;
            auto status=route.locateFix(offline,leg,xy,0,leg.lengthCm(),strip,p);
            if(status==sd::FixStatus::NoMatch && p.lateralMetres<=750)
                status=route.locateFix(offline,leg,xy,0,leg.lengthCm(),750,p);
            if(status==sd::FixStatus::Invalid)return {};
            nearest=std::min(nearest,p.lateralMetres);
            if(status!=sd::FixStatus::Ok){
                if(status==sd::FixStatus::Ambiguous)unresolved=std::min(unresolved,p.lateralMetres);
                continue;
            }
            Crossing hit{b.tt.anchors[i].chain+.01f*p.progressCm,p.lateralMetres};
            // Incident legs can both project onto the same station.
            if(nh && hit.chain-hits[nh-1].chain<=std::max(150.f,3.f*strip)){
                if(hit.distance<hits[nh-1].distance)hits[nh-1]=hit;
            }else hits[nh++]=hit;
        }
        bool unique=nh && unresolved>nearest+20;
        // A loop may run over the same track twice, hours apart. Compare
        // the passage times only when geometry leaves several occurrences.
        // One spatial match is still useful during a severe disruption.
        unsigned best=0;
        if(nh>1){
            auto q=b.plan();float peak=0,total=0;
            for(unsigned k=0;k<nh;++k){
                auto h=hits[k];if(h.distance>nearest+20)continue;
                auto p=q.at({uint32_t(fix.utc),h.chain,1,0,fix.sigmaM});
                float prior=p.phase==ridebook::Phase::Unknown?0:ridebook::SchedulePrior::overlap(p.seconds,p.radius);
                float w=std::max(.0001f,prior)/(1+h.distance*h.distance/(900+fix.sigmaM*fix.sigmaM));
                if(w>peak){peak=w;best=k;}
                total+=w;
            }
            if(peak<.90f*total)unique=false;
        }
        Evidence result{nearest,NAN};
        const auto& a=b.anchor;
        // The observation belongs at its own tick, before any extrapolation
        // for Bluetooth latency. An epoch from a different clock starts afresh.
        bool dated=a.fix.utc?int32_t(fix.ms-a.at)>=0 &&
            std::abs(fix.utc-a.fix.utc-int64_t((fix.ms-a.at)/1000))<=3:b.trip.fromCall();
        auto prior=dated?b.query(fix.ms):ridebook::RailQuery{};
        bool boarding=boardingSearch();
        auto noise=positionNoise(fix.phone).forGap(gap);
        if(boarding && fix.phone)noise.course.weight=model.boarding.courseWeight;
        noise=noise.forMotion(fix.uncertainty);
        ridebook::PositionFactor factor(fix.sigmaM,power,noise);
        float east=cosf(fix.lat*1.745329252e-7f)/.680720869f;
        auto course=noise.course.observe(fix.courseEast,fix.courseNorth,fix.kmh/3.6f);
        auto average=[&](float low,float high,unsigned,int){
            return cellMean(index,factor,raw,east,low,high,course);
        };
        float spatial=0;
        bool scored=prior.valid() && factor.cells(*prior.density,b.trip.selected,average,
                              b.fusion.velocities(),fix.kmh/3.6f,audit && count>=2?&spatial:nullptr);
        float lost=scored?factor.recovery(nearest):0;
        auto disruption=b.fusion.tuning().disruption;
        bool carry=boarding && disruption.episodes.enabled();
        if(scored){
            // Integrate the same tempered cell likelihoods for route odds.
            // Temper the residual, without changing the prior on reacquisition.
            float fallback=lost*powf(factor.likelihood(nearest*nearest),power-1);
            result.logMass=logf(factor.marginal+fallback);
            result.lag=prior.estimate.measuredLag;
            if(model.disruption.base && fix.kmh>=0 && std::isfinite(fix.kmh)){
                // On an automatic station clock the slow ranks already
                // contain the wait. Keep those same trajectories until a
                // new anchor takes over. Feeding their posterior back into
                // their own prior would amplify the wait at every epoch.
                disruption.condition(fix.ms,factor.disrupted,factor.marginal,fallback,carry?previousPlatform:0.f);
                if(!carry)b.fusion.disruption(disruption);
            }
            if(audit && count>=2)result.position=logf(spatial+fallback);
            // Keep the distribution on its cells unless a unique measurement
            // resolves finer detail than the grid, or supports a missing path.
            // A station atom, a loop and the two departure phases survive an
            // imprecise observation. Their motion laws get the evidence once.
            float resolution=factor.gridVariance+noise.mapM*noise.mapM;
            float lateral2=nearest*nearest;
            // A station observation can lie at the platform reference rather
            // than the centre-line. Preserve measured dwell and release times.
            if(fix.kmh<=2)for(unsigned j=0;j<n;++j){
                auto& station=b.tt.anchors[j];
                float x=(raw.x-station.east)*east,y=raw.y-station.north;
                lateral2=std::min(lateral2,x*x+y*y);
            }
            float error=fix.sigmaM*fix.sigmaM+lateral2;
            // A cached position can be the newest *fix* but still predate
            // tunnel, terrain or range observations. Score its own epoch on
            // those same trajectories. Re-gridding here would discard all
            // later likelihoods except the short radio replay. Keep the
            // reacquisition path when the observation needs new support.
            const auto& joint=b.trip.joint;
            auto state=joint.fix==a.fix.utc?joint.find(b.trip.selected):nullptr;
            bool retrospective=a.fix.utc && state && state->constrainedAfter(fix.ms);
            // A phone can resolve departure in speed before it resolves
            // position. A stationary grid has no moving cells to reweight.
            bool moving=false;
            if(unique && !retrospective && error>resolution && boarding && fix.phone &&
               noise.resolvesMotion(fix.kmh/3.6f,power)){
                auto d=trace({int(index),1,0},hits[best].chain).d;
                d.x*=east;
                float dot=d.x*fix.courseEast+d.y*fix.courseNorth;
                float forward=model.boarding.forward(dot,field::norm(d),noise.motion.alignment(fix.uncertainty));
                moving=noise.resolvesMotion(fix.kmh/3.6f,power*forward);
            }
            if(!unique || ((retrospective || (!moving && error>resolution)) && lost<=factor.evidence)){
                if(retrospective){
                    auto tuning=b.fusion.tuning();
                    float scatter=std::max(2.f,tuning.fraction*prior.estimate.point.speed);
                    auto p=a.covariance(scatter).after((fix.ms-a.at)*.001f,scatter,tuning.seconds);
                    factor.retain(p.correlation((state->lastContrast-fix.ms)*.001f,scatter,tuning.seconds));
                }
                factor.apply(b.trip,a.fix.utc,fix.ms);
                return result;
            }
        }
        if(!unique)return result;
        auto [chain,distance]=hits[best];
        RideReading r{0,fix.ms,uint32_t(fix.utc),0,fix.kmh,fix.sigmaM,raw,{chain,1,distance*distance},distance<=strip};
        ridebook::StationPlaces places; // Use the resident stops for this run.
        auto previous=b.anchor;
        r.record(b.tt,b.trip,0,&places);
        anchorRide(b.anchor,r,b.tt,b.trip,0,&places);
        serviceAnchor(b.anchor,previous,r,b.plan(),r.loc);
        // Even when a fix cannot supply a new centre, its likelihood
        // belongs on the previous cells. One epoch gets one update.
        if(b.anchor.at==fix.ms && b.anchor.fix.utc==fix.utc){
            if(!b.anchor.station && fix.kmh>=0 && fix.uncertainty.speed)
                b.anchor.speedVar=noise.motion.variance(1,fix.uncertainty);
            b.trip.traffic=b.pending;
            // Keep the hold clock fixed on retained cells. Only a new
            // spatial anchor can start another clearance trajectory.
            if(model.disruption.clearance)disruption.anchored=disruption.predict(fix.ms);
            if(model.disruption.clearance || carry)b.fusion.disruption(disruption);
        }
        else if(scored && b.anchor.fix.utc==previous.fix.utc)factor.apply(b.trip,previous.fix.utc,fix.ms);
        // Re-grid a resolved moving fix. Fuse along the same local track;
        // for reacquisition use the observation instead of averaging two
        // separated locations. Keep the unfiltered measurement in the journal.
        if(scored && b.anchor.at==fix.ms && !b.anchor.station && !prior.estimate.point.platform &&
           lost<=factor.evidence && prior.density->n==1 && fix.kmh>0){
            float spread=prior.estimate.positionSpread;
            float var=spread*spread+noise.mapM*noise.mapM;
            float error=fix.sigmaM*fix.sigmaM+distance*distance;
            float gain=var/(var+error);
            float delta=prior.estimate.point.chain-chain;
            b.anchor.fix.chain=chain+(1-gain)*delta;
            b.anchor.sigma=sqrtf(gain*error);
        }
        if(b.anchor.fix.utc==r.utc && r.kmh>=0 && r.kmh<3.6f)
            b.anchor.crossFix={raw.x,raw.y,chain,fix.sigmaM};
        return result;
    }
public:
    const ridebook::PositionNoise& positionNoise(bool phone)const{return phone?handset:onboard;}
    void positionNoise(bool phone,ridebook::PositionNoise model){(phone?handset:onboard)=model;}
    void branchNoise(BranchNoise tuning){model=tuning;}
    const BranchNoise& branchNoise()const{return model;}
    // Bind immutable tables before the first service selection.
    void progressPrior(const ridebook::DarwinPrior* value){runningPrior=value;}
    void serviceBudget(unsigned limit,Allocate get=std::malloc){
        budget=std::clamp(limit,2u,Limit);allocate=get;
    }
    unsigned serviceBudget()const{return budget;}
    static constexpr size_t extraBytes(){return sizeof(Extra);}
    void clear(){
        ++version;count=0;last=lastCold=0;lag.n=0;distinct=omitted=false;alignment={};track={};
        platform=0;cursor=0;std::fill_n(measured,History,0);
        for(auto& s:paths.data)s.route.remove();
        paths.release(2);
        zoneCheck=0;
    }
    bool competing()const{return distinct;}
    float localProbability()const{return trackMass(true);}
    float localGiven(unsigned i)const{return separate()?track[i].probability():alignment.probability();}
    bool diverted()const{return localProbability()>.5f;}
    bool incomplete()const{
        if(omitted)return true;
        for(unsigned i=1;i<count;++i)
            if(bool(paths[0].anchor.fix.utc)!=bool(paths[i].anchor.fix.utc))return true;
        return false;
    }
    const CardTrain& leader()const{return service(preferred()).train;}
    unsigned firstCall()const{return service(preferred()).first;}
    const ridebook::DatedCall& call(unsigned i)const{return service(preferred()).calls[i];}
    template<class Next> void events(uint32_t now,Next next){
        if(!ready() || diverted())return;
        unsigned active=preferred();
        for(unsigned i=0;i<count;++i){
            if(i!=active && (distinct || service(i).first!=service(active).first ||
                paths[i].tt.stations!=paths[active].tt.stations))continue;
            auto& b=paths[i];
            float w=distinct?1.f:i?1-primaryWeight():primaryWeight();
            if(w>0)b.fusion.events(b.tt,b.trip,b.anchor,now,[&](float mass){return next(mass*w);});
        }
    }
    unsigned generation()const{return version;}
    unsigned revision()const{
        unsigned r=version;
        for(unsigned i=0;i<count;++i)r=31*r+paths[i].trip.revision;
        return r;
    }
    // During a receiver gap the clock can follow a dated run across a
    // border. Test the same weighted paths as the ribbon. Keep this
    // display choice separate from the GPS zone latch and the UTC clock.
    int localZone(const WorldZones& zones,ZoneLatch& zone,int64_t utc,const MapEstimate& e,bool gap){
        if(!gap){zoneCheck=0;return zone.display();}
        if(!count || !e.visible() || !e.train.point.ok || e.axes.graph!=this || !e.axes.trace || e.density()->partial)
            return zone.display();
        if(!zoneCheck || utc<zoneCheck || utc-zoneCheck>=15){
            zoneCheck=utc;
            auto at=[&](field::V xy){return zones.locate(RailChart::latitude(xy),RailChart::longitude(xy));};
            int candidate=at(e.pose.p),offset=zones.offset(candidate,utc);
            if(offset!=WorldZones::Unknown){
                auto& law=*e.density();float mass=0;
                for(unsigned j=0;j<law.n;++j){
                    auto& p=law.paths[j];
                    for(int i=0;i<law.N;++i){
                        float w=p.mass*p.law.mass(i);
                        if(w<=0)continue;
                        auto xy=e.axes.at(j,.5f*(p.x[i]+p.x[i+1])).p;
                        if(zones.offset(at(xy),utc)==offset)mass+=w;
                    }
                }
                if(mass>=.975f*law.total)zone.projected=candidate;
            }
        }
        return zone.display();
    }
    bool ready()const{return count!=0;}
    bool inferred()const{return ready() && paths[preferred()].legs[0].inferred();}
    unsigned branches()const{return count;}
    float probability(unsigned i)const{return i<count?weights()[i]:0;}
    float primaryWeight()const{return probability(0);}
    float leadingWeight()const{return probability(preferred());}
    Branch& active(){return paths[preferred()];}
    Branch& branch(unsigned i){return paths[i];}
    const Branch& branch(unsigned i)const{return paths[i];}
    void receptionGain(const float* gain,bool sky,uint32_t at,bool repeated,uint32_t request,unsigned samples=0){
        Weights raw,logs;
        raw.fill(NAN);
        for(unsigned i=0;i<count;++i){
            if(paths[i].anchor.fix.utc || paths[i].trip.fromCall())raw[i]=gain[i];
            logs[i]=raw[i]*(sky?model.skyPower:model.radioPower);
        }
        fillMissing(logs);
        for(unsigned i=1;i<peers();++i){
            float before=ratio(i);
            if(i<count)odds[i].updateLogOdds(logs[0]-logs[i]);
            report(i,sky?(request?Log::PhoneTerrain:Log::Terrain):Log::Satellites,{at,0,request},
                   before,raw[0],raw[i],repeated?Log::Replay:0,NAN,NAN,NAN,samples);
        }
    }
    void relativeLogGain(float first,float second,bool sky=false,uint32_t at=0,bool repeated=false,uint32_t request=0){
        float gain[Limit]={first,second};receptionGain(gain,sky,at,repeated,request);
    }
    const StopName* stop(int i)const{
        unsigned k=preferred();
        return count && unsigned(i)<paths[k].tt.stations?&service(k).stops[i]:nullptr;
    }
    ridebook::Forecast forecast(uint32_t now){
        return ready()?active().query(now).estimate.point:ridebook::Forecast{};
    }
    // Each gain is already integrated over that branch's phases and motion.
    void signalGain(const float* gain,Log::Source source,Log::Stamp stamp){
        Weights raw;raw.fill(NAN);
        for(unsigned i=0;i<count;++i)if(gain[i]>0)raw[i]=logf(gain[i]);
        auto logs=raw;fillMissing(logs);
        for(unsigned i=1;i<peers();++i){
            float before=ratio(i);
            if(i<count)odds[i].updateLogOdds(logs[0]-logs[i]);
            report(i,source,stamp,before,raw[0],raw[i]);
        }
    }
    float height(float chain)const{return height(preferred(),chain);}
    float height(unsigned index,float chain)const{
        if(index>=count || !(chain>=0))return NAN;
        auto& b=paths[index];auto anchors=b.tt.anchors;auto n=b.tt.stations;
        if(chain>anchors[n-1].chain)return NAN;
        unsigned i=0;
        while(i+2<n && chain>=anchors[i+1].chain)++i;
        auto& l=b.legs[i];
        return b.context.height(i,l.startCm()+std::min(l.lengthCm(),uint32_t((chain-anchors[i].chain)*100+.5f)));
    }
private:
    // The branch budget is shared between trains and ambiguous routings.
    // Return the number of usable axes. Each has a separate timing law.
    unsigned load(RideFiles files,RideLookup& search,const CardTrain& t,unsigned slot,
                  bool alternatives,bool trafficTrial,bool& partial){
        auto& s=paths.table(slot);s.first=t.match.at.seq;
        unsigned used=0,branches=1,length=0;
        bool fallback=false,readError=false,limited=false;
        Log::Window reason=Log::Complete;
        auto finish=[&](Log::Window why,unsigned accepted=0){
            if(audit)audit->window(t,slot,accepted,s.first,length,used,why,fallback,readError);
            return accepted;
        };
        bool terminal=!t.departure && t.match.at.seq && t.match.at.seq+1==t.run.count && !t.match.repeated;
        if(!terminal && (!t.departure || t.next.utc<=t.departure))return finish(Log::Chronology);
        if(t.source>=RideRefs::Tables || !files.refs || !files.open || !files.refs->curves[t.source].bytes)
            return finish(Log::NoLayer);
        s.train=t;
        auto& route=s.route;auto& calls=s.calls;auto& stops=s.stops;
        auto source=t.source;
        // A terminal is a candidate for an arrival, too. Load its
        // incoming leg. The service clock holds at the last call.
        if(terminal){
            do{
                if(!s.first || t.match.at.seq-s.first>=Legs)return finish(Log::Terminal);
                --s.first;uint32_t station;
                if(!search.readCall(t,int(s.first)-t.match.at.seq,stops[0],calls[0],station))return finish(Log::CallRead);
                if(!stops[0].mapped())return finish(Log::Unmapped);
            }while(calls[0].flags&2);
        }
        MapBytes f;auto& layer=files.refs->curves[source];
        if(!files.open(files.ctx,2,layer,f) || f.len!=layer.bytes)return finish(Log::Open);
        auto get=[&](uint32_t page,uint8_t* out){
            bool ok=page<f.len/4096 && f.get(page*4096,out,4096);
            readError|=!ok;return ok;
        };
        uint8_t edition[32],digest[32],flags;
        if(!search.identity(source,edition,digest))return finish(Log::Identity);
        if(!route.open(get,f.len,edition,digest))return finish(Log::Header);
        auto& a=paths[slot];auto& b=paths[1];
        for(unsigned i=0;i<=Legs && s.first+i<t.run.count;++i){
            uint32_t station;
            if(!search.readCall(t,int(s.first+i)-t.match.at.seq,stops[i],calls[i],station)){reason=Log::CallRead;break;}
            if(!stops[i].mapped()){reason=Log::Unmapped;break;}
            auto xy=RailChart::point(stops[i].lon,stops[i].lat);
            ridebook::Anchor at{station,0,xy.x,xy.y};
            if(i){
                auto j=i-1;auto& leg=a.legs[j];unsigned taken;
                if(calls[j].departure>=calls[i].arrival){reason=Log::Chronology;break;}
                auto status=route.leg(get,t.run,s.first+j,leg,flags);
                if(status!=sd::PathStatus::Ok){
                    reason=status==sd::PathStatus::Missing?Log::Missing:status==sd::PathStatus::Uncertain?Log::Uncertain:
                           status==sd::PathStatus::OutsideLeg?Log::OutsideLeg:Log::Invalid;
                    break;
                }
                if(j && leg.startsWindow()){reason=Log::Seam;break;}
                if(!route.retain(get,leg,a.points+used,Vertices-used,taken,&limited)){reason=limited?Log::VertexLimit:Log::Retain;break;}
                used+=taken;
                if(leg.paired() && alternatives){
                    // Two independent forks would need four axes. End this
                    // read before the second fork and refill at a later call.
                    if(branches==2){reason=Log::SecondFork;break;}
                    if(!route.alternative(get,leg,b.legs[j])){reason=Log::Alternative;break;}
                    if(!route.retain(get,b.legs[j],b.points,&limited)){reason=limited?Log::VertexLimit:Log::AltRetain;break;}
                    auto p=route.shorterPrior();auto x=leg.lengthCm(),y=b.legs[j].lengthCm();
                    odds[1].start(x==y?.5f:x<y?p:1-p);branches=2;
                }else if(alternatives)b.legs[j]=leg; // Shared chords have a single owner.
                else if(leg.paired())partial=true;
            }
            for(unsigned k=slot;k<(alternatives?2:slot+1);++k){
                auto& branch=paths[k];
                if(i)at.chain=branch.tt.anchors[i-1].chain+.01f*branch.legs[i-1].lengthCm();
                branch.tt.anchors[i]=at;
            }
            if(!(calls[i].flags&2))length=i+1;
        }
        if(length<2)return finish(reason==Log::Complete?Log::TooShort:reason);
        if(terminal?calls[length-1].arrival!=t.here.utc:calls[0].departure!=t.departure)return finish(Log::Clock);
        if(reason==Log::Complete && s.first+Legs+1<t.run.count)reason=Log::CallLimit;
        auto key=t.key();
        bool extra=context.open(files,source);
        for(unsigned i=slot;i<slot+branches;++i){
            auto& b=paths[i];
            uint64_t id=(uint64_t(key.date)<<32)|uint32_t(key.run);
            bool loaded=extra && b.context.calls(context,t.run.first+s.first,b.tt.anchors,length,
                                                  a.legs,b.legs,key,id) &&
                b.profile.build(b.tt.anchors,length,scratch,[&](unsigned j,auto emit){
                    auto& l=b.legs[j];
                    return b.context.profile(context,j,l,emit) && (!l.inferred() || route.profile(get,l,emit));
                });
            if(!loaded){
                fallback=true;b.context.clear();
                if(!b.profile.load(route,get,b.legs,b.tt.anchors,length,scratch))return finish(Log::Profile);
            }
            if(!b.tt.bind(key,s.train.label,calls,length,id,b.profile.speeds(),b.context.tracks()))return finish(Log::Bind);
            b.start(key,trafficTrial,runningPrior);
            b.fusion.disruption(model.disruption);
        }
        return finish(reason,branches);
    }
public:
    void prepare(RideFiles files,RideLookup& search,const CardTrain& t,bool identified,bool opened=false,
                 bool trafficTrial=false){
        if(identified && !distinct && !omitted && covers(t))return;
        clear();
        if(!identified)return;
        if(opened || search.begin(files))count=load(files,search,t,0,true,trafficTrial,omitted);
        else if(audit)audit->window(t,0,0,t.match.at.seq,0,0,Log::Lookup,false);
        report(1,Log::Launch,{},0);
    }
    // A moving search can have many similarly plausible trains. Decide
    // the budget from its existing scores before reading more geometry.
    bool prepareCandidates(RideFiles files,RideLookup& search,const TrainPage& page,bool opened,float secondLogGain=0){
        if(page.n<2 || page.skipped || page.status!=sd::Status::Ok)return false;
        unsigned second=page.secondWindow();
        unsigned rows[Limit+1]{0,second},wanted=2;
        bool adaptive=page.trains[0].moving || model.boarding.wide;
        if(budget>2 && adaptive){
            uint16_t mask;unsigned n=std::min(budget,page.requestWidth(&mask));
            for(unsigned j=second+1;j<page.n && wanted<n;++j)
                if(mask&(1u<<j))rows[wanted++]=j;
        }
        // A refresh can reorder a set without changing its evidence.
        // Match every dated key before touching a single resident clock.
        // A lower read budget leaves the extra clocks and their evidence
        // intact. The next measurement can make any of them likely again.
        unsigned slots[Limit],used=0,matched=0;
        std::fill_n(slots,Limit,Limit);
        if(distinct && (wanted==count || adaptive)){
            for(unsigned j=0;j<wanted;++j)for(unsigned k=0;k<count;++k)
                if(!(used&(1u<<k)) && covers(page.trains[rows[j]],k)){
                    slots[j]=k;used|=1u<<k;++matched;break;
                }
            if(matched==wanted || matched==count){
                for(unsigned j=0;j<wanted;++j)if(slots[j]<Limit)
                    paths.table(slots[j]).train=page.trains[rows[j]];
                if(matched==wanted){
                    omitted=page.total>count || wanted<count;
                    for(unsigned k=0;k<count;++k)
                        for(unsigned h=0;h+1<paths[k].tt.stations;++h)omitted|=paths[k].legs[h].paired();
                    return false;
                }
            }
        }
        if(!opened && !search.begin(files)){
            if(audit)audit->window(page.trains[0],0,0,page.trains[0].match.at.seq,0,0,Log::Lookup,false);
            omitted=true;return false;
        }
        // A strict expansion keeps the old clocks, including their full
        // motion grids. Allocate the search's combined old mass among
        // them in the ratio given by their posterior. Only new services
        // receive fresh launch odds. An unavailable extra costs no history.
        unsigned retained=distinct && matched==count?count:0;
        float offset=0;
        if(retained){
            Weights correction{};
            for(unsigned k=0;k<count;++k){
                RouteOdds initial;
                initial.launch(service(0).train,service(k).train,model,0);
                correction[k]=-initial.logRatio()-logWeight(k);
            }
            offset=logMean(correction);
        }else clear();
        // A read can call the live projector. Keep count and coverage at
        // their published values until every new window has finished loading.
        // After clear() count stays zero throughout a destructive replacement.
        unsigned built=count;
        bool partial=page.total>wanted;
        for(unsigned k=0;k<retained;++k)
            for(unsigned h=0;h+1<paths[k].tt.stations;++h)partial|=paths[k].legs[h].paired();
        // A failed extra read cannot displace either of the first two
        // working windows. Try the original runner-up as their fallback.
        rows[wanted]=1;
        for(unsigned j=0;j<wanted+(second!=1);++j){
            if(j==wanted && built>=2)break;
            if(retained && slots[j]<Limit)continue;
            const auto& t=page.trains[rows[j]];
            bool duplicate=false;
            for(unsigned k=0;k<built;++k)duplicate|=ridebook::sameRun(t.key(),paths.table(k).train.key());
            if(duplicate){partial=true;continue;}
            if(!paths.reserve(built,allocate)){
                if(audit)audit->window(t,built,0,t.match.at.seq,0,0,Log::Memory,false);
                partial=true;break;
            }
            if(load(files,search,t,built,false,false,partial))++built;
            else partial=true;
        }
        count=built;omitted=partial;paths.release(count);distinct=count>=2;
        if(retained && retained==count)return false;
        lag.n=0; // Checkpoints describe this exact set of motion grids.
        for(unsigned i=std::max(1u,retained);i<count;++i){
            auto& first=paths.table(0).train;auto& next=paths.table(i).train;
            odds[i].launch(first,next,model,0);odds[i].updateLogOdds(offset);
            if(i==1 && secondLogGain && ridebook::sameRun(first.key(),page.trains[0].key()) &&
               ridebook::sameRun(next.key(),page.trains[second].key()))odds[i].updateLogOdds(-secondLogGain);
        }
        for(unsigned i=1;i<peers();++i)report(i,Log::Launch,{},i<retained?ratio(i):0);
        return distinct;
    }
    // A station observation sets the service clock, never a receiver fix.
    bool seed(ridebook::StationHint h){
        auto n=paths[0].tt.stations;
        if(!count || distinct || !h.utcMs || h.call>=n || !h.delay.valid())return false;
        h.line=0;h.board=0;h.end=n-1;h.lag=h.delay.quantile(.5f);
        for(unsigned i=0;i<count;++i){
            auto& b=paths[i];h.key=b.trip.selected;
            b.trip.pin(h.key,h);b.fusion.reset();
        }
        return true;
    }
    // A provider location scores existing trajectories. It has no Doppler
    // and cannot set the trip clock, create a station event or move a GPS anchor.
    bool provider(const sd::ReceiverEpoch& fix,float power,uint8_t* used=nullptr){
        if(!count || !(power>0))return false;
        Weights raw,logs;raw.fill(NAN);
        bool applied=false;
        for(unsigned i=0;i<count;++i){
            if((!used || !(*used&(1u<<i))) && (paths[i].anchor.fix.utc || paths[i].trip.fromCall()))
                raw[i]=delayed(i,fix,power).logMass;
            logs[i]=model.positionPower*raw[i];
            if(std::isfinite(raw[i])){
                applied=true;
                if(used)*used|=1u<<i;
            }
        }
        if(!applied)return false;
        fillMissing(logs);
        for(unsigned i=1;i<peers();++i){
            float before=ratio(i);
            if(i<count)odds[i].updateLogOdds(logs[0]-logs[i]);
            report(i,Log::Network,Log::Stamp::fix(fix),before,raw[0],raw[i]);
        }
        return true;
    }
    static bool valid(const sd::ReceiverEpoch& fix){
        return fix.utc>0 && fix.utc<=UINT32_MAX && fix.fraction<1000 &&
            fix.sigmaM>=0 && std::isfinite(fix.sigmaM) &&
            fix.lat>=-9000000 && fix.lat<=9000000 && fix.lon>=-18000000 && fix.lon<=18000000;
    }
    // Replay the ordered GPS queue only onto newly appended clocks. The
    // old clocks, alignment odds and receiver deduplication stay intact.
    void extend(unsigned first,const sd::ReceiverEpoch& fix,int64_t (&previous)[2]){
        if(!valid(fix))return;
        auto& stamp=previous[fix.phone];
        if(stamp>=fix.stamp())return;
        auto& noise=positionNoise(fix.phone);
        float gap=stamp?(fix.stamp()-stamp)*.001f:INFINITY;
        float power=noise.power(gap)*(fix.phone?noise.phonePower:1.f);
        stamp=fix.stamp();
        for(unsigned i=1;i<count;++i){
            Evidence e;
            if(i>=first && paths[i].tt.covers(uint32_t(fix.utc))){
                e=update(i,fix,power,gap);
                if(separate())track[i].observe(fix.stamp(),e.nearest,fix.networkM,fix.sigmaM,power,noise,model.alignment);
            }
            report(i,fix.phone?Log::PhoneFix:Log::BadgeFix,Log::Stamp::fix(fix),ratio(i),NAN,e.logMass,Log::Bootstrap);
        }
    }
    void observe(const sd::ReceiverEpoch& fix,bool bootstrap=false){
        if(!count || !valid(fix))return;
        // Condition once per receiver and UTC millisecond, including on
        // shortlist replay. Only samples from the same receiver share noise.
        int64_t key=fix.phone?-fix.stamp():fix.stamp();
        float gap=INFINITY;
        for(auto t:measured){
            if(t==key)return;
            if(t && (t<0)==fix.phone)gap=std::min(gap,float(std::abs(t-key))*.001f);
        }
        measured[cursor++%History]=key;
        if(paths[0].trip.fromCall() && paths[0].trip.hint.replacesPosition(fix.utc))return;
        auto& noise=positionNoise(fix.phone);
        float power=noise.power(gap)*(fix.phone?noise.phonePower:1.f);
        bool late=last && (fix.utc<=last || int32_t(fix.ms-lastAt)<0);
        // A newer position can refine the motion grid even if the
        // Bluetooth response arrived after more than one radio window.
        if(bootstrap || late || !rewindReception(fix.ms))lag.n=0;
        float elapsed=last && !late?float(fix.utc-last):0;
        if(!late){last=fix.utc;lastAt=fix.ms;}
        auto apply=[&](unsigned k){
            if(!paths[k].tt.covers(uint32_t(fix.utc)))return Evidence{};
            return late?delayed(k,fix,power,gap):update(k,fix,power,gap,platform);
        };
        Evidence obs[Limit];
        float lateral=NAN,local=localRatio();
        // Two alignments of one service can share a RouteCard read
        // cache. Only independent service windows can locate in parallel.
        ClockBatch::apply(distinct?dispatch:nullptr,count,[&](unsigned i){obs[i]=apply(i);});
        for(unsigned i=0;i<count;++i)lateral=fminf(lateral,obs[i].nearest);
        if(!late){
            if(separate()){
                for(unsigned i=0;i<count;++i)
                    track[i].observe(fix.stamp(),obs[i].nearest,fix.networkM,fix.sigmaM,power,noise,model.alignment);
            }else alignment.observe(fix.stamp(),lateral,fix.networkM,fix.sigmaM,power,noise,model.alignment);
        }
        Weights prior{};
        bool renewed=!late && boarding(fix,bootstrap?0:elapsed,prior);
        if(distinct && !bootstrap && model.pace.fraction>0 && elapsed>0)
            shareTiming(obs,ridebook::PositionFactor(fix.sigmaM,power,noise),model.pace.probability(elapsed));
        bool mixed=count>2 && !bootstrap && std::any_of(obs,obs+count,[](auto& e){return !std::isfinite(e.logMass);});
        auto identity=model;
        if(distinct)identity.positionPower*=model.serviceFixPower;
        auto logGain=mixed?mixedFix(obs,fix,identity):Weights{};
        // All comparisons use the same measured epoch and the same prior
        // on slot zero. The search already used bootstrap fixes for identity.
        for(unsigned i=1;i<peers();++i){
            auto& d=obs[0];auto& e=obs[i];auto& pair=odds[i];
            float before=renewed?prior[i]:ratio(i),transition=before,position=NAN;
            uint8_t flags=(bootstrap?Log::Bootstrap:0)|(late?Log::Late:0);
            if(i<count && !(bootstrap && distinct)){
                if(!distinct && std::isfinite(d.nearest) && std::isfinite(e.nearest))pair.segment(elapsed,model);
                transition=ratio(i);
                if(std::isfinite(d.logMass) && std::isfinite(e.logMass)){
                    pair.updateLogOdds(identity.positionPower*(d.logMass-e.logMass));
                    position=identity.positionPower*(d.position-e.position);
                }else if(mixed){
                    pair.updateLogOdds(logGain[0]-logGain[i]);
                    flags|=Log::Cold;
                }else{
                    pair.observe(fix.utc,d.nearest,e.nearest,fix.sigmaM,identity);
                    flags|=Log::Cold;position=ratio(i)-transition;
                }
            }
            report(i,fix.phone?Log::PhoneFix:Log::BadgeFix,Log::Stamp::fix(fix),before,d.logMass,e.logMass,
                   flags,transition,position,local);
        }
        if(lag.n)replayReception();
    }
    // Integrate mapped surface over the prior, including waits and both
    // alignments. Unknown cover and off-route mass give no training time.
    float openTrack(uint32_t at,const ridebook::RadioNoise& model){
        float open=0;auto weight=weights();
        for(unsigned k=0;k<count;++k){
            auto& b=paths[k];auto& map=b.profile.portals();
            if(!map.count(0))continue;
            auto a=ridebook::measuredAnchor(b.tt,b.trip,b.anchor,at);
            if(a.fix.utc && int32_t(at-a.at)<0)continue;
            if(!a.fix.utc && (!b.trip.fromCall() || b.trip.hint.clock(at)<1000ll*b.trip.hint.observed))continue;
            auto q=b.query(at);
            if(!q.valid())continue;
            auto& d=*q.density;auto speeds=b.fusion.velocities();
            float surface=0;
            for(unsigned j=0;j<d.n;++j){
                auto& p=d.paths[j];float mass=0;
                for(int i=0;i<d.N;++i){
                    int cell=p.reverse?d.N-1-i:i;
                    auto speed=speeds?speeds->moment(p.alternate,cell).mean:q.estimate.point.speed;
                    auto span=ridebook::PortalFactor::exposure(map,0,p.x[i],p.x[i+1],
                        model.portalM+model.surveySeconds*speed);
                    mass+=p.law.mass(i)*span.surface;
                }
                surface+=p.mass/d.total*mass;
            }
            open+=weight[k]*(1-d.omittedMass)*surface*(separate()?track[k].probability(false):1);
        }
        return std::clamp(open*(separate()?1:alignment.probability(false)),0.f,1.f);
    }
private:
    // The same samples update phase, position and the odds between
    // physical routes. Only add the change in marginal likelihood.
    unsigned applyReception(ridebook::RadioSeries rf,uint32_t now,bool repeated=false){
        float gain[Limit]={};unsigned added=0;
        for(unsigned i=0;i<count;++i){
            auto& b=paths[i];auto& joint=b.trip.joint;
            if((!b.anchor.fix.utc && !b.trip.fromCall()) || !b.profile.portals().count(0))continue;
            auto before=joint.find(b.trip.selected);
            float old=before && joint.fix==b.anchor.fix.utc?before->logGain():0;
            added=std::max(added,ridebook::RailFusion::conditionSeries(
                b.tt,b.trip,b.anchor,now,rf,b.profile.portals(),b.fusion.tuning()));
            if(auto p=joint.find(b.trip.selected))gain[i]=p->logGain()-old;
        }
        if(added || std::any_of(gain,gain+count,[&](float x){return x!=gain[0];}))
            receptionGain(gain,false,rf.n?rf.event(rf.n-1).at:now,repeated,0,added);
        return added;
    }
    bool currentReception()const{
        for(unsigned i=0;i<count;++i)if(lag.revision[i]!=paths[i].trip.revision)return false;
        return lag.n>0;
    }
    void markReception(){
        for(unsigned i=0;i<count;++i)lag.revision[i]=paths[i].trip.revision;
    }
    void checkpoint(unsigned slot){
        auto& snapshot=lag.prior[slot];snapshot.odds=odds;
        for(unsigned i=0;i<count;++i){
            auto& j=paths[i].trip.joint;auto& s=snapshot.state[i];
            s.n=j.n;s.views=j.views;s.fix=j.fix;s.at=j.at;
            if(j.n==1)s.run=j.runs[0];
        }
    }
    void repeatView(unsigned index){
        auto at=lag.reports[index].at;
        float gain[Limit]={};
        for(unsigned i=0;i<count;++i){
            auto& field=lag.panels[lag.view[index]-1][i];
            if(!field.n)continue;
            auto& b=paths[i];auto q=b.query(at);
            if(!q.valid())continue;
            auto& d=*q.density;auto noise=b.fusion.tuning().view;
            ridebook::PositionFactor factor(0,1);
            bool changed=false;
            auto score=[&](float lo,float hi,unsigned,int){
                auto span=ridebook::PortalFactor::exposure(b.profile.portals(),0,lo,hi,noise.portalM);
                float sky=span.surface*noise.resolution(hi-lo);
                float value=1+roundf(255*sky)/255*field.response(.5f*(lo+hi),noise);
                changed|=value!=1;
                return value;
            };
            if(!factor.cells(d,b.trip.selected,score))continue;
            auto a=ridebook::measuredAnchor(b.tt,b.trip,b.anchor,at);
            gain[i]=logf(factor.apply(b.trip,a.fix.utc,at));
            auto& j=b.trip.joint;auto& history=j.views;
            history.at=at;history.chain=d.median();++history.panels;
            if(changed)++j.runs[0].views;
        }
        receptionGain(gain,true,at,true,lag.request[lag.view[index]-1]);
    }
    void repeat(unsigned first,unsigned n){
        unsigned end=first+n;
        while(first<end){
            if(lag.view[first]){repeatView(first++);continue;}
            unsigned stop=first+1;
            while(stop<end && !lag.view[stop])++stop;
            auto p=lag.reports+first;
            applyReception({p,stop-first,0,stop-first,0,UINT32_MAX},lag.reports[stop-1].at,true);
            first=stop;
        }
    }
    bool rewindReception(uint32_t at){
        if(!currentReception() || int32_t(lag.reports[lag.n-1].at-at)<=0)return false;
        unsigned split=0;
        while(split<lag.n && int32_t(lag.reports[split].at-at)<=0)++split;
        unsigned block=split/lag.Block;
        auto& snapshot=lag.prior[block];
        // An older fix or intervening evidence needs the retrospective
        // likelihood on the existing cells. Never undo that evidence.
        for(unsigned i=0;i<count;++i){
            auto& s=snapshot.state[i];auto& a=paths[i].anchor;
            if(s.n>1 || (s.n && int32_t(s.at-at)>0) || (a.fix.utc && int32_t(a.at-at)>0))return false;
        }
        auto previous=odds;odds=snapshot.odds;
        for(unsigned i=1;i<peers();++i)report(i,Log::Rollback,{at},count>1?previous[i].logRatio():0);
        for(unsigned i=0;i<count;++i){
            auto& s=snapshot.state[i];auto& trip=paths[i].trip;auto& j=trip.joint;
            j.n=s.n;j.views=s.views;j.fix=s.fix;j.at=s.at;
            if(s.n)j.runs[0]=s.run;
            ++trip.revision;
        }
        unsigned first=block*lag.Block;
        repeat(first,split-first);
        if(split)lag.trim(split);
        return true;
    }
    void replayReception(){
        // Recompute the portal integrals on the new cells. The recorded
        // contrasts and correlation weights stay fixed: train the receiver
        // once, at reception, including when several old fixes arrive.
        checkpoint(0);
        repeat(0,std::min(lag.n,lag.Block));
        if(lag.n>lag.Block){
            checkpoint(1);repeat(lag.Block,lag.n-lag.Block);
        }
        markReception();
    }
    void beginReception(){
        if(!currentReception())lag.n=0;
        if(lag.n==2*lag.Block){
            lag.prior[0]=lag.prior[1];lag.trim(lag.Block);
        }
        if(lag.n%lag.Block==0)checkpoint(lag.n/lag.Block);
    }
public:
    bool conditionViews(const ridebook::RailRadio& rf,uint32_t at,uint32_t now,
                        ridebook::RailView* views,const bool* use,uint32_t request=0){
        beginReception();
        bool changed=false,applied[Limit]={};float gain[Limit]={};
        for(unsigned i=0;i<count;++i)if(use[i]){
            auto& b=paths[i];auto& joint=b.trip.joint;
            auto p=joint.find(b.trip.selected);
            float old=p && joint.fix==b.anchor.fix.utc?p->logGain():0;
            if(!views[i].apply(b.tt,b.trip,b.anchor,now,rf))continue;
            applied[i]=changed=true;
            if(auto q=joint.find(b.trip.selected))gain[i]=q->logGain()-old;
        }
        if(!changed)return false;
        receptionGain(gain,true,at,false,request);
        // Keep the entire old posterior if a late panel or a full site
        // cache closes the sequence that can be replayed exactly in time.
        unsigned slot=lag.next;
        if((lag.n && int32_t(at-lag.reports[lag.n-1].at)<0) ||
           std::find(lag.view,lag.view+lag.n,slot+1)!=lag.view+lag.n){
            lag.n=0;return true;
        }
        for(unsigned i=0;i<count;++i){
            auto& f=lag.panels[slot][i];f.n=0;
            if(applied[i])views[i].save(f);
        }
        lag.request[slot]=request;
        lag.next=(slot+1)%lag.Views;
        lag.view[lag.n]=slot+1;
        lag.reports[lag.n++].at=at;markReception();
        return true;
    }
    void condition(const ridebook::RailRadio& rf,uint32_t now){
        if(!count || !rf.count())return;
        beginReception();
        unsigned added=applyReception(rf.recent(),now);
        if(!added)return;
        // A bulk import at train selection becomes part of the next
        // checkpoint. Only append a new, individually observed report.
        if(added!=1 || rf.latest().at!=now || rf.line()!=0 ||
           (lag.n && int32_t(now-lag.reports[lag.n-1].at)<0)){lag.n=0;return;}
        lag.view[lag.n]=0;lag.reports[lag.n++]=rf.latest();markReception();
    }
    field::Pose trace(field::Axis axis,float shift,float* reached=nullptr)const{
        if(unsigned(axis.id)>=count)return {{},{},0,-1,field::Free};
        auto& b=paths[axis.id];auto points=b.tt.anchors;auto n=b.tt.stations;
        float at=std::clamp(axis.s+shift,0.f,points[n-1].chain);
        if(reached)*reached=at-axis.s;
        unsigned i=0;while(i+2<n && at>=points[i+1].chain)++i;
        auto& leg=b.legs[i];
        auto cm=std::min(uint32_t((at-points[i].chain)*100+.5f),leg.lengthCm());
        auto chord=leg.chord(cm);
        if(!chord)return {{},{},0,-1,field::Free};
        auto& first=chord[0];auto& next=chord[1];
        auto from=RailChart::fine(first.x,first.y),delta=RailChart::fine(next.x,next.y)-from;
        auto xy=from+delta*(float(leg.startCm()+cm-first.cm)/(next.cm-first.cm));
        return {xy,delta*(1/std::max(.01f,field::norm(delta))),0,axis.id,field::Coasting};
    }
    ridebook::RailGoal goal(const ridebook::Forecast& f)const{
        auto& b=paths[preferred()];
        if(!f.ok || unsigned(f.next)>=b.tt.stations)return {};
        // A diversion weakens the detailed speed strip. Keep the broader
        // running pace, based on the time allowed between calls.
        auto& next=b.tt.anchors[f.next];
        float pace=0;
        if(f.next>0){
            auto q=b.plan();
            float seconds=float(q.arr(f.next)-q.dep(f.next-1));
            if(seconds>0)pace=std::min(ridebook::LegSpeed::Top,
                (next.chain-b.tt.anchors[f.next-1].chain)/seconds);
        }
        return {{next.east,next.north},pace,true};
    }
    bool position(MapEstimate& e,ridebook::PositionDensity& d,uint32_t now,const Network* network=nullptr,
                  bool pinned=true){
        if(!ready())return false;
        unsigned k=preferred(),available=0;
        ridebook::RailQuery other[Limit]{};
        ClockBatch::apply(dispatch,count,[&](unsigned i){other[i]=paths[i].query(now);});
        for(unsigned i=0;i<count;++i)
            if(other[i].valid() && other[i].density->n<=2)available|=1u<<i;
        Weights routes{};
        if(separate() && available){
            routes=planned(available);
            for(unsigned i=0;i<count;++i)if(routes[i]>routes[k])k=i;
        }
        if(available && !(available&(1u<<k))){
            for(unsigned i=0;i<count;++i)if((available&(1u<<i)) &&
                  (!(available&(1u<<k)) || logWeight(i)>logWeight(k)))k=i;
        }
        auto& b=paths[k];auto& q=other[k];
        if(!available){
            if(!diverted() || !network || !e.network(d,*network,now*.001f,"local rail"))return false;
            if(pinned)for(unsigned j=0;j<d.n;++j)d.paths[j].key=b.trip.selected;
            d.partial=true;e.stationUnresolved=true;
            return true;
        }
        // The median is conditional on the more likely physical alignment.
        // Preserve the actual phase cells, including all atoms at platforms.
        auto& law=*q.density;
        d.clear();d.total=law.total;d.n=law.n;d.partial=law.partial || omitted;
        d.tracks=law.tracks;d.crossFix=law.crossFix;d.measuredStop=law.measuredStop;
        std::copy_n(law.paths,d.n,d.paths);
        auto project=[&](float s,int,float v,field::State state){
            auto pose=trace({int(k),1,0},s);pose.v=v;pose.state=state;return pose;
        };
        e.service(q.estimate,&d,true,b.anchor.fix.utc && now-b.anchor.at<=3000,true,project);
        if(!e.visible())return false;
        e.source="card-route";
        e.axes.graph=this;
        e.axes.trace=[](const void* ctx,field::Axis a,float s,float* reached){
            return static_cast<const CardPassage*>(ctx)->trace(a,s,reached);};
        if(d.n>2)return false; // one pinned clock, up to two phases
        e.axes.dated=count;
        for(unsigned i=0;i<count;++i)e.axes.routes[i].key=paths[i].trip.selected;
        for(unsigned j=0;j<d.n;++j){
            e.axes.origin[j]={int(k),1,0};e.axes.cover[j]=&b.profile.portals();
        }
        if(count>1){
            auto w=weights();
            if(available!=(1u<<count)-1){
                d.partial=true;
                float represented=0,peak=-INFINITY;
                for(unsigned i=0;i<count;++i)if(available&(1u<<i)){
                    represented+=w[i];peak=std::max(peak,logWeight(i));
                }
                d.omittedMass=std::max(0.f,1-represented);
                // Even a very unlikely available route has a conditional law.
                float total=0;
                for(unsigned i=0;i<count;++i)if(available&(1u<<i))total+=(w[i]=expf(logWeight(i)-peak));
                for(unsigned i=0;i<count;++i)w[i]/=total;
            }
            if(separate())w=routes;
            float main=w[k];
            for(unsigned j=0;j<d.n;++j)d.paths[j].mass*=main/d.total;
            float variance=main*e.train.positionSpread*e.train.positionSpread,nearby=main*e.train.nearby;
            float speedMass=std::isfinite(e.train.meanSpeed)?main:0;
            float speedVariance=speedMass*e.train.speedSpread*e.train.speedSpread;
            e.train.trackProbability*=main;e.train.meanSpeed=speedMass?main*e.train.meanSpeed:0;
            for(unsigned i=0;i<count;++i){
                if(i==k || !(available&(1u<<i)))continue;
                auto& alt=*other[i].density;
                auto& route=e.axes.routes[i];
                route.tracks=alt.tracks;route.stop=alt.measuredStop;route.fix=alt.crossFix;
                auto& second=other[i].estimate.point;
                auto centre=trace({int(i),1,0},second.chain);
                route.centre=second.chain-field::dot(centre.p-e.pose.p,centre.d);
                if(!distinct){
                    auto a=b.tt.anchors,c=paths[i].tt.anchors;
                    unsigned leg=0;
                    while(leg+2<b.tt.stations && e.loc.s>=a[leg+1].chain)++leg;
                    float length=a[leg+1].chain-a[leg].chain;
                    float fraction=length>0?(e.loc.s-a[leg].chain)/length:0;
                    route.centre=c[leg].chain+fraction*(c[leg+1].chain-c[leg].chain);
                }
                float mass=w[i];
                for(unsigned j=0;j<alt.n;++j){
                    e.axes.origin[d.n]={int(i),1,0};
                    e.axes.cover[d.n]=&paths[i].profile.portals();
                    auto& p=d.paths[d.n++];p=alt.paths[j];p.mass*=mass/alt.total;
                    e.addMoments(d,d.n-1,variance,nearby);
                }
                d.partial|=alt.partial;
                auto& forecast=other[i].estimate;
                if(std::isfinite(forecast.meanSpeed)){
                    speedMass+=mass;e.train.meanSpeed+=mass*forecast.meanSpeed;
                    // Each spread is RMS about its own displayed speed. Shift
                    // the second moment to the same origin before mixing.
                    float dv=second.speed-e.train.point.speed;
                    speedVariance+=mass*(forecast.speedSpread*forecast.speedSpread+
                        dv*(dv+2*(forecast.meanSpeed-second.speed)));
                }
                e.speedKnown=e.train.speedKnown=e.speedKnown && other[i].estimate.speedKnown &&
                    fabsf(e.pose.v-second.speed)<=std::max(6.f,.30f*e.pose.v);
            }
            d.total=1;e.train.positionSpread=sqrtf(variance);e.train.nearby=nearby;
            // A clock past its last retained leg has no speed marginal.
            e.train.meanSpeed=speedMass?e.train.meanSpeed/speedMass:NAN;
            if(speedMass)e.train.speedSpread=sqrtf(std::max(0.f,speedVariance/speedMass));
        }
        // Keep smaller odds in the filter. Bound extra map work to
        // changes above the forecast mass tolerance (one in 10000).
        if(localProbability()>=.0001f){
            MapEstimate local;
            if(network && local.network(localLaw,*network,now*.001f,"local rail",{},field::UnassistedSeconds,
                                         count>2?field::BeamSize:field::BeamSize-d.n,pinned?goal(q.estimate.point):ridebook::RailGoal{})){
                e.includeLocal(d,local,trackMass(false),localProbability());
                if(!pinned)for(unsigned i=e.axes.localBegin;i<e.axes.localEnd;++i)d.paths[i].key={};
            }else if(diverted()){
                e={};e.source="route-unresolved";return false;
            }else d.partial=true;
        }
        if(d.partial){e.stationUnresolved=true;e.speedKnown=e.train.speedKnown=false;}
        return true;
    }
    bool ahead(field::Pose& pose,uint32_t now,uint32_t lookMs=25000){
        if(!ready())return false;
        auto& b=active();
        if(!b.query(now).valid())return false;
        auto p=b.fusion.ahead(b.tt,b.trip,b.anchor,now,lookMs);
        if(!p.ok)return false;
        pose=trace({int(preferred()),1,0},p.chain);pose.v=p.speed;return true;
    }
};
}
