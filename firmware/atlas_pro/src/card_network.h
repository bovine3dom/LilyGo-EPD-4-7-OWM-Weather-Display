// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "elevation.h"
#include "card_chart.h"
#include "../../../tools/field_atlas/rail_tiles.hpp"
#include "../../../tools/ridebook/rail_fan.hpp"
#include "../../../tools/ridebook/rail_evidence.hpp"
#include "../../../tools/ridebook/position_factor.hpp"
#include <new>
#include <optional>

namespace badge::card {
// Rebuild a small topological graph in local metres. Grade-separated tracks keep their OSM
// node identities. Neither the paint loop nor prediction follows a pointer back to the card.
class LocalRails:private RailChart {
    static constexpr unsigned Bits=field::BeamSize>6?15:13,Nodes=1u<<Bits,Links=field::BeamSize>6?29600:7400;
    struct Window {field::V centre;float half;};
    static constexpr unsigned Windows=field::BeamSize>6?96:24;
    Window extra[Windows];unsigned windows=0;
    struct Vertex {field::V xy;uint32_t low;uint16_t high,first;};
    struct Link {uint16_t a,b,nextA,nextB,flags;};
    Vertex vertex[Nodes];Link links[Links];unsigned n=0,used=0;
    field::V centre{};float half=0,xScale=1;
    field::V metres(field::V p)const{return {p.x*xScale,p.y};}
    unsigned insert(const field::tiles::Node& p){
        unsigned i=uint32_t(p.id*2654435761u)>>(32-Bits);
        while(vertex[i].high){
            if(vertex[i].low==uint32_t(p.id) && vertex[i].high==1+(p.id>>32))return i;
            i=(i+1)%Nodes;
        }
        if(used>=Nodes*7/8)return Nodes;
        ++used;vertex[i]={metres(point(p.x,p.y)),uint32_t(p.id),uint16_t(1+(p.id>>32)),0};
        return i;
    }
    field::tiles::Box box(field::V p,float extent)const{
        float lon=dx*xScale;
        return {900000+int(floorf((p.x-extent)/lon)),4710000+int(floorf((p.y-extent)/dy)),
                900000+int(ceilf((p.x+extent)/lon)),4710000+int(ceilf((p.y+extent)/dy))};
    }
    bool add(const field::tiles::Edge& e){
        auto a=insert(e.a),b=insert(e.b);if(a==Nodes || b==Nodes || n==Links)return false;
        if(field::norm(node(a)-node(b))<.1f)return true;
        auto flags=uint16_t(((e.flags&7)>1?2:0)|((e.flags&8)?1:0)|((e.flags&32)?4:0));
        // Two ways can describe the same physical edge with different
        // tags. Count its heading once, including across window seams.
        for(unsigned j=vertex[a].first;j;){
            auto& prev=links[j-1];
            if(prev.a==a && prev.b==b){
                prev.flags=((flags|prev.flags)&1)|(flags&prev.flags);return true;
            }
            j=prev.a==a?prev.nextA:prev.nextB;
        }
        links[n]={uint16_t(a),uint16_t(b),vertex[a].first,vertex[b].first,flags};
        vertex[a].first=vertex[b].first=uint16_t(++n);
        return true;
    }
public:
    void forget(){half=0;n=windows=0;}
    bool covers(field::V pos)const{
        auto d=metres(pos)-centre;return half && std::max(fabsf(d.x),fabsf(d.y))<half*.72f;
    }
    bool load(MapBytes file,field::V fix,field::V velocity){
        namespace r=field::tiles;
        forget();auto mem=ps_malloc(sizeof(r::RailTiles));if(!mem)return false;
        MapBuf<r::RailTiles> tiles(new(mem) r::RailTiles);
        auto rd=[&](uint32_t pg,uint8_t* out){return pg<file.len/4096 && file.get(size_t(pg)*4096,out,4096);};
        if(!tiles->open(rd,file.len))return false;
        float lat=47.1f+fix.y/111132.f;xScale=cosf(lat*.01745329252f)/.680720869f;
        if(xScale<.25f)return false;
        for(float extent:{4000.f,1800.f,700.f}){
            n=used=0;for(auto& v:vertex)v.high=0;
            float speed=field::norm(velocity);centre=metres(fix);
            if(speed>4)centre=centre+velocity*(extent*.44f/speed);
            bool full=false;
            auto status=tiles->detail(rd,box(centre,extent),12500,[&](const r::Edge& e){
                if(!full)full=n==3000 || !add(e);
            });
            if(status==r::Result::Ok && !full){half=extent;return true;}
            if(status!=r::Result::TooWide && !full)break;
        }
        forget();return false;
    }
    // Use observed geometry, never distance to a previous prediction.
    // Outside the complete tile window the map supplies no information.
    // Its nearest boundary limits the distance we can establish inside.
    float distance(field::V p,float nearest=-1)const{
        auto d=p-centre;
        float radius=half-std::max(fabsf(d.x),fabsf(d.y));
        if(!(radius>0))return NAN;
        if(nearest>=0)return std::min(radius,nearest);
        // Provider-only evidence can reweight the track bank without
        // a graph search. In that case compute the residual here.
        float best=radius*radius;
        for(unsigned i=0;i<n;++i){
            auto a=node(links[i].a)-p,b=node(links[i].b)-p;
            if((a.x*b.x>0 && std::min(a.x*a.x,b.x*b.x)>best) ||
               (a.y*b.y>0 && std::min(a.y*a.y,b.y*b.y)>best))continue;
            auto v=b-a;
            auto q=a+v*std::clamp(-field::dot(a,v)/field::dot(v,v),0.f,1.f);
            best=std::min(best,field::dot(q,q));
        }
        return sqrtf(best);
    }
    bool loaded(int i)const{
        auto inside=[&](field::V p,float h){
            auto d=node(i)-p;return std::max(fabsf(d.x),fabsf(d.y))<=h;
        };
        if(inside(centre,half))return true;
        for(unsigned j=0;j<windows;++j)if(inside(extra[j].centre,extra[j].half))return true;
        return false;
    }
    bool room()const{return windows<Windows && n<Links && used+2<=Nodes*7/8;}
    // Extend only at a connected frontier. Stage a complete window before
    // publishing it: a failed read must preserve the previous graph and
    // every edge number held in the receiver history.
    bool extend(MapBytes file,int nodeId){
        namespace r=field::tiles;
        if(!room() || loaded(nodeId))return false;
        auto at=node(nodeId);unsigned cap=std::min({(Nodes*7/8-used)/2,Links-n,1800u});
        auto mem=ps_malloc(sizeof(r::RailTiles));if(!mem)return false;
        MapBuf<r::RailTiles> tiles(new(mem) r::RailTiles);
        auto rd=[&](uint32_t pg,uint8_t* out){return pg<file.len/4096 && file.get(size_t(pg)*4096,out,4096);};
        if(!tiles->open(rd,file.len))return false;
        MapBuf<r::Edge> staged(static_cast<r::Edge*>(ps_malloc(cap*sizeof(r::Edge))));
        if(!staged)return false;
        for(float size:{3600.f,1600.f,700.f}){
            unsigned count=0;
            auto status=tiles->detail(rd,box(at,size),12500,[&](const r::Edge& e){
                if(count<cap)staged.get()[count]=e;
                ++count;
            });
            if(status==r::Result::TooWide || count>cap)continue;
            if(status!=r::Result::Ok)return false;
            for(unsigned j=0;j<count;++j)add(staged.get()[j]);
            extra[windows++]={at,size};return true;
        }
        return false;
    }
    field::V node(int i)const{return vertex[i].xy;}
    field::Edge edge(int i)const{auto& e=links[i];return {e.a,e.b,uint8_t(e.flags)};}
    bool onRoute(int)const{return false;}
    template<class F> void incident(unsigned i,F f)const{
        for(unsigned j=vertex[i].first;j;){auto& e=links[j-1];f(j-1);j=e.a==i?e.nextA:e.nextB;}
    }
    template<class F> void nearby(field::V p,float r,F f)const{
        for(unsigned i=0;i<n;++i){auto e=links[i];auto a=node(e.a),b=node(e.b);
            if(std::max(a.x,b.x)>=p.x-r && std::min(a.x,b.x)<=p.x+r &&
               std::max(a.y,b.y)>=p.y-r && std::min(a.y,b.y)<=p.y+r)f(i);}
    }
    field::V ground(field::V p)const{return metres(p);}
    field::Fix project(field::Fix f)const{f.p=metres(f.p);return f;}
    field::V chartPoint(field::V p)const{p.x/=xScale;return p;}
    field::Pose chart(field::Pose p)const{
        p.p=chartPoint(p.p);p.d.x/=xScale;float l=field::norm(p.d);if(l>.01f)p.d=p.d*(1.f/l);return p;
    }
};
class Network {
    // Keep a checkpoint before each observation for the live reply window.
    // Longer cache ages condition the leading checkpoint.
    using Bank=field::Tracker<LocalRails,true,true>;
    static constexpr unsigned Slots=80*rail_limits::history;
    LocalRails rails;Bank tracker{rails};
    mutable ridebook::RailFan<LocalRails> fan{rails};
    mutable ridebook::PositionDensity preview;
    // Keep an untouched receiver checkpoint for late inserts, revised
    // phone solutions and graph reloads. Only the conditioned bank is
    // projected. Forward fixes propagate the earlier code likelihoods.
    std::optional<Bank> conditioned;
    const Bank& positionBank()const{return conditioned?*conditioned:tracker;}
    void resetFan(){fan.clear();codes={};closed={};conditioned.reset();}
    bool blocked=false;
    struct Entry {field::Fix fix;bool phone;std::optional<Bank> prior;int64_t key=0;float residual=NAN;bool provider=false;
        float distance=NAN;ridebook::MobilityOdds mode;
        ridebook::StandFilter stand;
    };
    ridebook::MobilityOdds initial;
    ridebook::StandFilter initialStand;
    static float speed(const field::Fix& f){
        return f.speedMeasured?(f.speedOnly>=0?f.speedOnly:field::norm(f.velocity)):-1;
    }
    Entry history[Slots];unsigned head=0,count=0;
    std::optional<field::Fix> beforeLoad;
    Entry& entry(unsigned i){return history[(head+i)%Slots];}
    const Entry& entry(unsigned i)const{return history[(head+i)%Slots];}
    bool dirty=false,failed=false;uint32_t attempted=0;
    unsigned anchor()const{
        unsigned i=count;
        while(i && entry(i-1).provider)--i;
        return (i?i:count)-1;
    }
    // Rebuild from measurements even while the SD graph is loading.
    // Centre signed boot seconds in the unsigned filter clock. This
    // includes pre-boot cached fixes and preserves order across UTC sync.
    static uint32_t epoch(const field::Fix& f){return (1u<<31)+lroundf(f.t);}
    void updateStand(unsigned start){
        for(unsigned j=start;j<count;++j){
            auto& e=entry(j);auto& s=e.stand;
            s=j?entry(j-1).stand:initialStand;
            auto& f=e.fix;
            if(e.provider || !f.speedMeasured || !std::isfinite(f.p.x) || !std::isfinite(f.p.y) || epoch(f)<=s.last)continue;
            // Keep the checkpoint in chart coordinates. Measure the east
            // displacement at this latitude, independent of graph reloads.
            float scale=cosf((47.1f+f.p.y/111132.f)*.01745329252f)/.680720869f;
            if(!(scale>0))continue;
            s.x=(s.x-f.p.x)*scale;
            s.observe(epoch(f),speed(f),0,f.p.y,f.sigma,{},f.uncertainty);
            s.x=f.p.x+s.x/scale;
        }
    }
    void replay(unsigned start){
        bool forward=start && start+1==count && entry(start).fix.t>entry(start-1).fix.t;
        if(forward){fan.clear();codes=closed;}
        else resetFan();
        blocked=false;
        bool measured=false;
        for(unsigned j=0;j<start;++j)measured|=!entry(j).provider;
        if(!start && beforeLoad){tracker.earlier(rails.project(*beforeLoad));beforeLoad.reset();}
        for(unsigned i=start;i<count;++i){
            auto& e=entry(i);e.prior.emplace(tracker);
            auto fix=rails.project(e.fix);
            bool external=e.provider && measured;
            auto advance=[&](Bank& b){
                if(external)b.earlier(fix,true);
                else b.update(fix,i && (entry(i-1).phone!=e.phone || entry(i-1).provider!=e.provider));
            };
            advance(tracker);
            if(conditioned)advance(*conditioned);
            if(!std::isfinite(e.distance))e.distance=rails.distance(fix.p,external?-1:tracker.nearestMetres);
            e.mode=i?entry(i-1).mode:initial;
            e.mode.observe(fix.t,e.distance,fix.sigma,speed(fix),mobility,fix.uncertainty);
            if(external)continue;
            measured|=!e.provider;
            e.residual=NAN;
            // Use the support at the fix time, never distance to a later
            // extrapolation or a held component from the previous fix.
            field::Component c;
            if(tracker.component(fix.t,0,c) && c.age==0)
                e.residual=field::norm(c.mean.p-fix.p);
        }
    }
public:
    ridebook::MobilityNoise mobility;
    // The closed prefix lives in the Kalman beam. Later observations
    // retain the full path and rank likelihood until the next fix.
    struct Cursor {unsigned revision=0;int64_t through=0,used=0;bool waiting=false;} codes,closed;
    void rangeVersion(unsigned v){
        if(codes.revision!=v){
            if(codes.used || conditioned)resetFan();
            codes=closed={v};
        }
    }
    bool canScore()const{return count && !dirty && !codes.waiting;}
    bool roll(const ridebook::RollingTrace& trace){
        if(!count || dirty)return false;
        fan.observedStand=fan.departure.publicShare>0?observedStand():0;
        return fan.roll(positionBank(),entry(anchor()).fix.t,trace);
    }
    template<class Vote> bool condition(uint32_t tick,Vote vote,int64_t stamp=0){
        if(!canScore())return false;
        float start=entry(anchor()).fix.t;
        auto ms=uint32_t(std::llround(double(start)*1000.));
        float dt=int32_t(tick-ms)*.001f;
        if(stamp && dt<0 && codes.used==closed.used){
            if(!conditioned)conditioned.emplace(tracker);
            auto& bank=*conditioned;
            bool applied=bank.conditionPast([&](const field::Component& c,float offset){
                auto location=[&](float x){return rails.chart(bank.trace(c.origin,x,nullptr));};
                return vote(location,offset,offset,c.speed,c,-dt);
            });
            if(applied){
                closed={codes.revision,stamp,stamp};fan.clear();return true;
            }
        }
        fan.observedStand=fan.departure.publicShare>0?observedStand():0;
        return fan.condition(positionBank(),start+std::max(0.f,dt),preview,
            [&](auto trace,float a,float b,float speed,const field::Component& c){
                auto location=[&](float x){return rails.chart(trace(x));};
                return vote(location,a,b,speed,c,std::max(0.f,-dt));
            });
    }
    void episodeNoise(ridebook::EpisodeNoise model){
        auto& e=fan.episodes;
        if(e.onsetS!=model.onsetS || e.holdS!=model.holdS || e.brake!=model.brake){
            if(codes.used)codes=closed;
            fan.forgetEvidence();
        }
        e=model;
    }
    void searchMotion(bool search){
        departureNoise(search?ridebook::departureTrial():ridebook::DepartureNoise{});
        episodeNoise(search?ridebook::searchCycle:ridebook::EpisodeNoise{});
    }
    void departureNoise(ridebook::DepartureNoise model){
        // The distances associated with the quantiles change when the
        // service clock takes over from the unidentified departure clock.
        auto& d=fan.departure;
        if(d.probability!=model.probability || d.waitSeconds!=model.waitSeconds ||
           d.cruise!=model.cruise || d.slowMps!=model.slowMps ||
           d.directionSeconds!=model.directionSeconds || d.publicShare!=model.publicShare){
            if(codes.used)codes=closed;
            fan.forgetEvidence();
        }
        d=model;
    }
    float observedStand()const{
        if(!count)return 0;
        auto& e=entry(anchor());auto& s=e.stand;
        if(!s.last)return 0;
        float age=epoch(e.fix)-s.last;
        return s.seconds*s.probability*expf(-age/ridebook::StandNoise{}.persistence);
    }
    float modeMass(bool rail)const{
        return count && !dirty?entry(count-1).mode.probability(rail):rail?mobility.railPrior:1-mobility.railPrior;
    }
    void reset(){initial={};initialStand={};head=count=0;failed=dirty=blocked=false;beforeLoad.reset();rails.forget();tracker.reset();resetFan();}
    float residual(int64_t stamp,bool phone)const{
        for(unsigned i=count;i>0;--i){
            auto& e=history[(head+i-1)%Slots];
            if(e.key==stamp && e.phone==phone)return e.residual;
        }
        return NAN;
    }
    void observe(field::Fix fix,bool phone=false,int64_t stamp=0,bool provider=false){
        unsigned i=count;
        while(i && entry(i-1).fix.t>fix.t)--i;
        if(!i && count==Slots){
            // Overflow outside the lag window: keep the current epoch and
            // fold the older sample into the first checkpoint on replay.
            initial.observe(fix.t,rails.distance(rails.ground(fix.p)),fix.sigma,speed(fix),mobility,fix.uncertainty);
            if(!dirty){
                tracker.~Bank();new(&tracker) Bank(*entry(0).prior);
                tracker.earlier(rails.project(fix));replay(0);
            }else beforeLoad=fix;
            return;
        }
        if(!dirty && i<count){
            // The checkpoints all reference these same resident rails.
            tracker.~Bank();new(&tracker) Bank(*entry(i).prior);
        }
        if(count==Slots){
            if(i){initial=entry(0).mode;initialStand=entry(0).stand;head=(head+1)%Slots;--i;}
            --count;
        }
        for(unsigned j=count;j>i;--j){
            entry(j).fix=entry(j-1).fix;entry(j).phone=entry(j-1).phone;
            entry(j).distance=entry(j-1).distance;
            entry(j).key=entry(j-1).key;entry(j).residual=entry(j-1).residual;entry(j).provider=entry(j-1).provider;
        }
        entry(i).distance=NAN;
        entry(i).fix=fix;entry(i).phone=phone;entry(i).key=stamp;entry(i).residual=NAN;entry(i).provider=provider;++count;
        updateStand(i);
        bool reload=dirty;
        dirty=!rails.covers(entry(anchor()).fix.p);
        if(!dirty){
            if(reload){tracker.reset();i=0;}
            replay(i);
        }
    }
    // Read-only coverage diagnostics. A pending reload belongs to the old anchor.
    const LocalRails* residentRails()const{return count && !dirty?&rails:nullptr;}
    bool fetchingAnchor()const{return dirty;}
    bool due(uint32_t now)const{
        if(dirty)return !failed || now-attempted>=30000;
        return fan.pending()>=0 && rails.room() && (!blocked || now-attempted>=30000);
    }
    bool refresh(uint32_t now,MapBytes tracks){
        if(!due(now))return false;
        if(!dirty){
            attempted=now;
            blocked=!rails.extend(tracks,fan.pending());
            if(!blocked)resetFan();
            return !blocked;
        }
        auto f=entry(anchor()).fix;tracker.reset();attempted=now;
        failed=!rails.load(tracks,f.p,f.velocity);if(failed)return false;
        replay(0);dirty=false;return true;
    }
    bool component(float t,int i,field::Component& out,field::TravelLimit limit={})const{
        if(!count || dirty || !positionBank().component(t,i,out,limit))return false;
        out.mean=rails.chart(out.mean);return true;
    }
    bool distribution(float t,unsigned slots,ridebook::RailGoal goal,ridebook::PositionDensity& d,
                      field::Axis* origin,field::Pose& pose,float* marker=nullptr)const{
        if(!count || dirty)return false;
        if(goal.known)goal.next=rails.ground(goal.next);
        fan.observedStand=fan.departure.publicShare>0?observedStand():0;
        if(!fan.project(positionBank(),t,slots,goal,d,origin,pose,marker))return false;
        pose=rails.chart(pose);return true;
    }
    bool relative(field::Axis a,field::Axis b,float& zero,int& sign)const{
        return tracker.relative(a,b,zero,sign);
    }
    field::Pose trace(field::Axis a,float s,float* reached)const{
        auto& bank=positionBank();
        return rails.chart(fan.routed(a)?fan.trace(bank,a,s,reached):bank.trace(a,s,reached));
    }
    field::Pose sweep(field::Axis a,float s,field::TraceSpan& span)const{
        if(fan.routed(a))return trace(a,s,nullptr);
        field::V point;
        if(span.position(s,point)){
            auto pose=span.pose;pose.p=rails.chartPoint(point);return pose;
        }
        span.pose=rails.chart(positionBank().trace(a,s,nullptr,&span));return span.pose;
    }
    bool predict(float t,field::Pose& pose,ridebook::RailGoal goal={})const{
        field::Axis a[field::BeamSize];
        return distribution(t,field::BeamSize,goal,preview,a,pose);
    }
};
}
