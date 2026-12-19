// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include "line_motion.h"
#include "../../../tools/ridebook/rail_fusion.hpp"
#include "../../../tools/ridebook/rail_fan.hpp"
#include <type_traits>
namespace badge {
namespace card {class Network;}
// Graph hypotheses have distinct distance axes. Keep their projectors with
// the probabilities, rather than borrowing the active timetable's polyline.
struct MapAxes {
    // Each dated service can have two departure phases. Local railway
    // alternatives and the unassigned position keep their own slots.
    static constexpr unsigned Services=rail_limits::services,Rails=2*Services+field::BeamSize,Slots=Rails+1;
    field::Axis origin[Rails]{};
    const void* graph=nullptr;
    field::Pose (*trace)(const void*,field::Axis,float,float*)=nullptr;
    field::Pose (*sweep)(const void*,field::Axis,float,field::TraceSpan&)=nullptr;
    // Each route has its own tunnel boundaries. A local graph can
    // supply a pose without a corresponding dated railway.
    const ridebook::RailPortals* cover[Rails]{};
    // The density owns the primary track table. Each additional clock
    // has different platform atoms, chainage and cross-track evidence.
    struct Route {
        ridebook::TrackTable tracks;
        ridebook::PlatformTracks stop;
        ridebook::CrossFix fix;
        float centre=NAN;
        ridebook::RunKey key{};
    } routes[Services];
    unsigned dated=0;
    const Route& route(unsigned i)const{
        unsigned id=origin[i].id;
        return routes[id<dated?id:0];
    }
    float centre(unsigned i,float fallback)const{
        if(!dated || plane(i) || local(i))return fallback;
        float v=route(i).centre;return std::isfinite(v)?v:fallback;
    }
    float graphCentre=NAN;
    int line=0;
    field::V station{};
    // The final path can be the east/west marginal of an isotropic
    // unassigned position. It has no rail origin, platform or service.
    unsigned area=Slots;
    bool onFoot=false; // the marker belongs to this conditional
    bool plane(unsigned i)const{return i==area;}
    // A selected train can take rails outside its timetable geometry.
    // Keep these axes distinct, even if an edge and a route share an ID.
    unsigned localBegin=0,localEnd=0;
    const void* localGraph=nullptr;
    decltype(trace) localTrace=nullptr;
    bool local(unsigned i)const{return i>=localBegin && i<localEnd;}
    bool other(unsigned i)const{return origin[i].id!=origin[localBegin?0:localEnd].id;}
    field::Pose at(unsigned i,float s,float* reached=nullptr)const{
        if(plane(i)){if(reached)*reached=s;return {station+field::V{s,0},{1,0},0,-1,field::Free};}
        return local(i)?localTrace(localGraph,origin[i],s,reached):trace(graph,origin[i],s,reached);
    }
    bool same(unsigned i,unsigned j)const{
        if(plane(i) || plane(j))return i==j;
        if(local(i)!=local(j))return false;
        auto a=origin[i],b=origin[j];return a.id==b.id && a.s==b.s && a.dir==b.dir;
    }
};
struct MapEstimate {
private:
    const ridebook::PositionDensity* posterior=nullptr;
public:
    bool scheduleOnly=false,queried=false,stationUnresolved=false;
    field::Pose pose{};badge::Location loc;ridebook::RailEstimate train{};const char* source="no-fix";bool speedKnown=false;
    MapAxes axes;
    bool visible()const{return posterior && posterior->n && posterior->total>0;}
    const ridebook::PositionDensity* density()const{return visible()?posterior:nullptr;}
    bool hollow()const{return stationUnresolved || !visible() || !train.precise();}

    // Keep the confidence test for diagnostics. A broad but complete
    // speed law still supplies a useful, coarsely rounded estimate.
    int estimatedKmh()const{
        if(!visible() || train.pastEnd)return -1;
        if(speedKnown && pose.v>=0 && std::isfinite(pose.v))return int(lroundf(pose.v*3.6f));
        // A truncated shortlist still has a speed conditional on the
        // displayed train. Keep it approximate and the marker hollow.
        if(posterior->partial){
            auto& f=train.point;
            return f.ok && f.speed>=0 && std::isfinite(f.speed)?5*int(lroundf(f.speed*(3.6f/5))):-1;
        }
        if(!(train.meanSpeed>=0) || !std::isfinite(train.meanSpeed))return -1;
        if(train.point.platform && posterior->atom(train.point.chain)>.5f)return 0;
        return 5*int(lroundf(train.meanSpeed*(3.6f/5)));
    }

    // Reject a detached point or a stale query. A pinned service has no
    // support on other lines, even when it has insufficient observations.
    template<class Project> bool service(ridebook::RailEstimate estimate,const ridebook::PositionDensity* law,
                                        bool bound,bool fresh,bool supported,Project project){
        auto& f=estimate.point;
        bool valid=f.ok && law && law->n && law->total>0 && law->median()==f.chain;
        // The age of the receiver sample affects the label and the
        // motion law. It cannot turn a rejected alignment into evidence.
        if(!bound && (!valid || !supported))return false;
        *this={};queried=true;
        if(!valid){source="route-unresolved";return true;}
        posterior=law;train=estimate;
        loc={f.chain,f.dir,0};pose=project(f.chain,f.dir,f.speed,field::Coasting);
        if(train.trackCount)pose.p={train.platformPoint.east,train.platformPoint.north};
        speedKnown=train.speedKnown;scheduleOnly=train.scheduleOnly;
        source=fresh && !scheduleOnly?"rail + fix":(train.reports || train.views)?"rail + signal":scheduleOnly?"rider-schedule":
            train.pastEnd?"end-of-table":f.platform?"scheduled-stop":"scheduled-run";
        return true;
    }
    template<class Project> bool line(ridebook::PositionDensity& d,const LineMotion& m,Coast c,
                                      uint32_t now,float length,Project project){
        if(!c.ok || !(m.sigma>0))return false;
        float age=(now-m.at)*.001f;
        auto w=ridebook::RailWindow::reachable(m.chain,m.dir,std::min(age,field::UnassistedSeconds),m.mps,m.sigma,1);
        if(!m.dir)w.low=2*m.chain-w.high;
        d.clear();
        ridebook::RailFusion::unassisted(d,c.chain,m.mps,age,{m.sigma*m.sigma,0,1},1,
            std::max(0.f,std::min(w.low,c.chain)),std::min(length,std::max(w.high,c.chain)));
        if(!d.n)return false;
        posterior=&d;
        loc={d.median(),c.dir,0};
        train.nearby=d.nearby(loc.s);train.positionSpread=d.spread(loc.s);
        pose=project(loc.s,c.dir,c.speed,c.speedKnown?field::Coasting:field::Stale);
        source=c.speedKnown?"line-coast":"rail-hold";speedKnown=c.speedKnown;
        return true;
    }
    template<class Graph> bool network(ridebook::PositionDensity& d,const Graph& g,float t,const char* name,
                                       field::TravelLimit limit={},float horizon=field::UnassistedSeconds,
                                       unsigned slots=field::BeamSize,ridebook::RailGoal goal={}){
        d.clear();
        axes.graph=&g;
        axes.trace=[](const void* ctx,field::Axis a,float s,float* reached){
            return static_cast<const Graph*>(ctx)->trace(a,s,reached);};
        if constexpr(std::is_same_v<Graph,card::Network>){
            if(!g.distribution(t,slots,goal,d,axes.origin,pose,&axes.graphCentre))return false;
        }else for(int i=0;i<field::BeamSize;++i){
            field::Component c;
            if(!g.component(t,i,c,limit))continue;
            if(d.n==slots){d.partial=true;break;}
            float weight=expf(-c.cost);
            if(!(weight>0))continue;
            // Each path is parameterised by displacement about its own prediction.
            // Endpoints and undecided forks receive all mass that reaches them.
            float sigma=sqrtf(c.xx);
            auto w=ridebook::RailWindow::reachable(0,1,std::min(c.age,horizon),c.speed,sigma,sqrtf(c.vv));
            float lo=std::min(0.f,w.low-c.travel),hi=std::max(0.f,w.high-c.travel);
            if(!c.speed)lo=-hi;
            unsigned k=d.n;
            axes.origin[k]=c.origin;
            axes.at(k,lo,&lo);axes.at(k,hi,&hi);
            // Graph edges are storage cuts, not different railways. Translate
            // the symmetric law and its two physical limits together. Reuse
            // an earlier origin only with a unique continuation both ways.
            float centre=0;
            for(unsigned j=0;j<k;++j){
                if(j && axes.same(0,j))continue;
                int sign;
                if(!g.relative(axes.origin[j],c.origin,centre,sign))continue;
                axes.origin[k]=axes.origin[j];
                if(sign<0){float old=lo;lo=-hi;hi=-old;}
                lo+=centre;hi+=centre;
                break;
            }
            ridebook::RailFusion::unassisted(d,centre,c.speed,c.age,{c.xx,c.xv,c.vv},weight,lo,hi);
            if(!k && d.n)pose=c.mean;
        }
        if(!d.n){axes={};return false;}
        // Use the conditional median on the winning railway. Keep the
        // alternatives in the distribution, with their own distance axes.
        posterior=&d;
        auto primary=[&](unsigned j){return axes.same(0,j);};
        float weight=0;
        for(unsigned j=0;j<d.n;++j)if(primary(j))weight+=d.paths[j].mass;
        if constexpr(!std::is_same_v<Graph,card::Network>)axes.graphCentre=d.medianOf(primary,weight);
        float centre=axes.graphCentre;
        auto median=axes.at(0,centre);
        pose.p=median.p;pose.d=median.d;pose.edge=median.edge;
        float nearby=0,variance=0;
        for(unsigned j=0;j<d.n;++j){
            auto& p=d.paths[j];
            if(primary(j)){
                nearby+=p.mass*(p.below(centre+25,true)-p.below(centre-25));
                variance+=p.mass*p.secondMoment(centre);
            }else{
                auto branch=axes.at(j,0);
                auto delta=median.p-branch.p;
                float along=field::dot(delta,branch.d);
                float across=delta.x*branch.d.y-delta.y*branch.d.x;
                variance+=p.mass*(p.secondMoment(along)+across*across);
            }
        }
        train.nearby=nearby/d.total;train.positionSpread=sqrtf(variance/d.total);
        train.trackProbability=weight/d.total;
        if(d.partial)stationUnresolved=true;
        // GGA can continue to locate a moving train after Doppler drops out.
        speedKnown=pose.state==field::Coasting || (pose.state==field::Tracked && pose.v>0);
        source=pose.state==field::Stale && !std::is_same_v<Graph,card::Network>?"held":name;
        return true;
    }
    // Integrate each cell's chord in ground metres relative to the
    // displayed point. At a platform both endpoints coincide.
    void addMoments(const ridebook::PositionDensity& d,unsigned j,float& variance,float& nearby)const{
        auto& p=d.paths[j];
        float east=cosf((47.1f+pose.p.y/111132.f)*.017453293f)/.680720869f;
        auto delta=[&](float x){
            auto v=axes.at(j,x).p-pose.p;v.x*=east;return v;
        };
        auto a=delta(p.x[0]);
        for(int i=0;i<d.N;++i){
            auto b=p.x[i+1]==p.x[i]?a:delta(p.x[i+1]);
            float mass=p.mass*p.law.mass(i);
            variance+=mass*(field::dot(a,a)+field::dot(a,b)+field::dot(b,b))/3;
            auto v=b-a;float l2=field::dot(v,v),offset=field::dot(a,v);
            float outside=field::dot(a,a)-25*25;
            if(l2==0)nearby+=outside<=0?mass:0;
            else if(float disc=offset*offset-l2*outside;disc>0){
                float r=sqrtf(disc);
                nearby+=mass*std::max(0.f,std::min(1.f,(r-offset)/l2)-std::max(0.f,(-r-offset)/l2));
            }
            a=b;
        }
    }
    // Mix two conditional distributions of the same train. Keep the
    // winning conditional median on its own track. Map, evidence and
    // recorder all consume the resulting cells and the same projectors.
    void includeLocal(ridebook::PositionDensity& d,const MapEstimate& local,float planMass,float localMass){
        const auto& g=*local.density();
        bool detour=localMass>planMass;
        unsigned first=detour?g.n:0;
        axes.localBegin=detour?0:d.n;axes.localEnd=axes.localBegin+g.n;
        axes.localGraph=local.axes.graph;axes.localTrace=local.axes.trace;
        auto key=d.paths[0].key;
        for(unsigned j=d.n;j-->0;){
            auto& p=d.paths[first+j];
            if(first){
                p=d.paths[j];axes.origin[first+j]=axes.origin[j];axes.cover[first+j]=axes.cover[j];
            }
            p.mass=planMass*(p.mass/d.total);
        }
        for(unsigned j=0;j<g.n;++j){
            unsigned i=axes.localBegin+j;
            axes.origin[i]=local.axes.origin[j];axes.cover[i]=nullptr;
            auto& p=d.paths[i];p=g.paths[j];p.key=key;p.mass=localMass*(p.mass/g.total);
        }
        d.n+=g.n;d.total=1;
        d.omittedMass=planMass*d.omittedMass+localMass*g.omittedMass;
        d.partial|=d.omittedMass>.0001f;
        if(detour){
            pose=local.pose;loc=local.loc;train=local.train;speedKnown=local.speedKnown;
            source="local rail";scheduleOnly=false;axes.graphCentre=local.axes.graphCentre;
            stationUnresolved=pose.state==field::Stale;
        }
        float w=detour?localMass:planMass;
        train.trackProbability*=w;train.nearby*=w;
        float variance=w*train.positionSpread*train.positionSpread;
        for(unsigned j=0;j<d.n;++j)if(axes.local(j)!=detour)
            addMoments(d,j,variance,train.nearby);
        train.positionSpread=sqrtf(variance);
    }
    // Preserve all railway phases on their own axes. Append the plane
    // marginal without sorting so that every projector keeps its index.
    // As with alternative railways, use the winning conditional median.
    void includeArea(ridebook::PositionDensity& d,field::V centre,float spread,float area,float rail){
        static_assert(ridebook::PositionDensity::Limit>=MapAxes::Slots);
        if(!visible() || !(spread>0 && area>0 && rail>0) || d.n>MapAxes::Rails)return;
        for(unsigned j=0;j<d.n;++j)d.paths[j].mass*=rail/d.total;
        d.total=rail+area;
        d.omittedMass*=rail;
        axes.station=centre;axes.area=d.n;
        auto& p=d.paths[d.n++];p={};p.mass=area;p.sigma=spread;
        for(int i=0;i<=d.N;++i)p.x[i]=spread*ridebook::MotionLaw::z(i);
        p.low=p.x[0];p.high=p.x[d.N];
        if(area>rail){
            axes.onFoot=true;
            if(train.point.ok)axes.graphCentre=train.point.chain;
            train={};loc={};speedKnown=scheduleOnly=false;stationUnresolved=true;
            source="unassigned";pose={centre,{},0,-1,field::Free};
            float variance=area*spread*spread,nearby=0;
            for(unsigned j=0;j<axes.area;++j)addMoments(d,j,variance,nearby);
            train.trackProbability=area;train.positionSpread=sqrtf(variance);
            train.nearby=nearby+area*(-expm1f(-.5f*625/(spread*spread)));
        }else{
            float s=train.positionSpread;
            auto delta=centre-pose.p;
            train.positionSpread=sqrtf(rail*s*s+area*(spread*spread+field::dot(delta,delta)));
            train.nearby*=rail;train.trackProbability*=rail;
        }
    }
    // A verified walk away from a platform is a two-dimensional measurement.
    // The profile is one marginal of the isotropic station position law.
    void station(ridebook::PositionDensity& d,field::V sample,float sigma,float age){
        if(!(sigma>0))return;
        d.clear();float spread=hypotf(sigma,age);
        ridebook::RailFusion::unassisted(d,0,0,0,{spread*spread,0,0},1,-INFINITY,INFINITY);
        if(!d.n)return;
        posterior=&d;axes.onFoot=true;axes.area=0;axes.station=sample;
        pose={sample+field::V{d.median(),0},{},0,-1,field::Free};
        source="station";stationUnresolved=true;train.positionSpread=d.spread(d.median());
        train.nearby=-expm1f(-.5f*625/(spread*spread));
    }
};
// Accumulate independent station observations and line constraints. These
// are inputs to fusion; a held display point is never an observation.
class RailDisplay {
    field::V stationFix{},stop{},walkFrom{},boardFrom{};LineMotion lane;
    float stationSigma=0;uint32_t stationTick=0;
    bool rail=false,platform=false,foot=false,haveTick=false,walkingSample=false,boarding=false,other=false;
    uint32_t tick=0,walkAt=0,walkLast=0,boardAt=0,stationAt=0;
public:
    bool atStation()const{return foot;}bool independent()const{return other;}
    const LineMotion& measured()const{return lane;}
    void stationEstimate(MapEstimate& out,ridebook::PositionDensity& d,uint32_t now)const{
        if(foot)out.station(d,stationFix,stationSigma,(now-stationTick)*.001f);
    }
    template<class Project,class Band> void observe(uint32_t now,field::V raw,field::V course,float kmh,float sigma,int line,Location on,field::Pose graph,
                                        float nearest,bool measuredStop,bool picked,float length,float scheduleChain,Project project,Band band){
        if(haveTick && int32_t(now-tick)<=0)return;
        haveTick=true;tick=now;bool measured=std::isfinite(kmh) && kmh>=0;float v=measured?kmh/3.6f:0;
        bool verified=graph.edge>=0 && graph.state==field::Tracked;float d=std::clamp(2.5f*sigma+6,22.f,55.f);
        bool away=(nearest<0 || nearest>d) && (on.s<0 || on.lateral2>d*d);
        if(measuredStop && (!measured || kmh<=2)){
            if(!platform){stop=raw;platform=true;}
            stationAt=now;walkingSample=false;
            if(!picked && !rail && !verified)foot=true;
        }
        if(platform && measured && v>4 && (verified || (on.s>=0 && on.lateral2<55*55)))platform=walkingSample=false;
        if(platform && now-stationAt>600000)platform=walkingSample=false;
        if(!foot && platform && measured && v>=.35f && v<=3 && sigma<=25 && away && field::norm(raw-stop)>std::max(32.f,3*sigma)){
            if(!walkingSample || now-walkLast>3500){walkAt=now;walkFrom=raw;walkingSample=true;}
            walkLast=now;
            if(now-walkAt>=8000 && field::norm(raw-stop)>field::norm(walkFrom-stop)+6){foot=true;rail=false;lane={};boarding=false;}
        }else walkingSample=false;
        if(foot){
            // A station position is measured. A forecast for the train that just left cannot move it.
            if(sigma<=40 && field::norm(raw-stop)<550){
                stationFix=raw;stationSigma=std::max(3.f,sigma);stationTick=now;}
            bool runs=measured && v>=5 && (verified || (on.dir && on.s>=0 && on.lateral2<=45*45));
            if(!runs){boarding=false;return;}
            if(!boarding || now-boardAt>20000){boarding=true;boardAt=now;boardFrom=raw;return;}
            if(now-boardAt<2000 || field::norm(raw-boardFrom)<25)return;
            foot=platform=boarding=false;
        }
        float nearGate=std::clamp(3*sigma,25.f,55.f);bool fit=on.s>=0 && (on.lateral2<=nearGate*nearGate || (picked && on.dir && on.lateral2<=150*150));
        bool measuredGraph=verified && nearest>=0 && nearest<=nearGate && field::norm(graph.p-raw)<=nearGate+15;
        bool alternative=measuredGraph && (on.s<0 || std::sqrt(on.lateral2)>nearest+std::max(45.f,3*sigma));
        // The global graph is an independent proposal. A good fix on a different railway can replace the old route immediately.
        if(alternative){other=true;lane={};}else if(fit)other=false;
        float velocity=measured?v:lane.line==line+1?lane.mps:NAN;
        float uncertainty=hypotf(std::max(3.f,sigma),on.s>=0?sqrtf(on.lateral2)/6:0);
        // The unrestricted projection can also recover a wrong chain on the same line after a tunnel.
        if(measuredGraph && fit && lane.line==line+1 && std::fabs(on.s-lane.chain)>120+(now-lane.at)*.125f &&
           field::norm(project(on.s,on.dir,v,field::Tracked).p-graph.p)<nearGate+20)lane={};
        if(!other && lane.line==line+1 && lane.dir && length>0){float dt=(now-lane.at)*.001f;
            float spread=std::min(4000.f,35+dt*6),reach=120+dt*125;
            float centre=std::clamp(dt>3 && std::isfinite(scheduleChain)?scheduleChain:lane.chain+lane.dir*lane.mps*std::min(dt,70.f),0.f,length);
            RailBand search{centre,std::max(0.f,lane.chain-reach),std::min(length,lane.chain+reach),spread,std::max(10.f,sigma),raw,course,on.s>=0 && on.dir?on.dir:lane.dir};
            auto m=band(search);if(m.s>=0){float noise=std::max(9.f,sigma)+std::sqrt(m.lateral2)/6;
                float gain=spread*spread/(spread*spread+noise*noise);
                if(gain>=.01f){uncertainty=noise*sqrtf(gain);on=m;on.s=std::clamp(centre+gain*(m.s-centre),search.lo,search.hi);fit=true;}else fit=false;}
        }
        if(!other && fit && std::isfinite(velocity)){
            lane.observe(line+1,on.s,on.lateral2,on.dir,velocity,true,now,INFINITY,uncertainty);
            if(lane.line==line+1 && lane.at==now)rail=true;}
        if(verified || (!fit && graph.edge>=0 && graph.state==field::Coasting))rail=true;
    }
};
}
