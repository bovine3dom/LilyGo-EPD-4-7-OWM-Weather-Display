// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include "line_motion.h"
#include "../../../tools/ridebook/rail_fusion.hpp"
namespace badge {
struct MapEstimate {
    bool scheduleOnly=false,queried=false,stationUnresolved=false;
    field::Pose pose{};badge::Location loc;ridebook::RailEstimate train{};const char* source="no-fix";bool speedKnown=false,visible=false;
    bool hollow()const{return stationUnresolved || (queried?!train.precise():pose.state!=field::Tracked);}
    // A selected train has support only on its own route. An empty
    // distribution must never expose an old marker from the wider graph.
    template<class Project> bool service(ridebook::RailEstimate estimate,bool bound,bool fresh,bool gap,Project project){
        auto& f=estimate.point;
        if(!bound && (!f.ok || (!gap && !fresh)))return false;
        *this={};queried=true;train=estimate;
        if(!f.ok){source="route-unresolved";return true;}
        loc={f.chain,f.dir,0};pose=project(f.chain,f.dir,f.speed,field::Coasting);
        if(train.trackCount)pose.p={train.platformPoint.east,train.platformPoint.north};
        visible=true;speedKnown=train.speedKnown;scheduleOnly=train.scheduleOnly;
        source=fresh && !scheduleOnly?"rail + fix":(train.fades || train.views)?"rail + signal":scheduleOnly?"rider-schedule":
            train.pastEnd?"end-of-table":f.platform?"scheduled-stop":"scheduled-run";
        return true;
    }
};
// This state constrains the displayed position. Its output never enters the ride recorder or the matcher.
class RailDisplay {
    field::Pose held{},stationPose{};field::V stop{},walkFrom{},boardFrom{};LineMotion lane;
    bool rail=false,platform=false,foot=false,haveTick=false,walkingSample=false,boarding=false,other=false;
    uint32_t tick=0,walkAt=0,walkLast=0,boardAt=0,stationAt=0;
public:
    bool atStation()const{return foot;}bool independent()const{return other;}bool hasRail()const{return rail;}
    struct Result {bool visible=false;field::Pose pose{};Location loc{};const char* source="finding-rail";bool speed=false;};
    template<class Project,class Band> void observe(uint32_t now,field::V raw,field::V course,float kmh,float sigma,int line,Location on,field::Pose graph,
                                        float nearest,bool measuredStop,bool picked,float length,float scheduleChain,Project project,Band band){
        if(haveTick && int32_t(now-tick)<=0)return;
        haveTick=true;tick=now;bool measured=std::isfinite(kmh) && kmh>=0;float v=measured?kmh/3.6f:0;
        bool verified=graph.edge>=0 && graph.state==field::Tracked;float d=std::clamp(2.5f*sigma+6,22.f,55.f);
        bool away=(nearest<0 || nearest>d) && (on.s<0 || on.lateral2>d*d);
        if(measuredStop && (!measured || kmh<=2)){
            if(!platform){stop=raw;platform=true;}
            stationAt=now;walkingSample=false;
            if(!picked && !rail && !verified){foot=true;stationPose={raw,{},0,-1,field::Free};}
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
            if(sigma<=40 && field::norm(raw-stop)<550)stationPose={raw,{},v,-1,field::Free};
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
        // The unrestricted projection can also recover a wrong chain on the same line after a tunnel.
        if(measuredGraph && fit && lane.line==line+1 && std::fabs(on.s-lane.chain)>120+(now-lane.at)*.125f &&
           field::norm(project(on.s,on.dir,v,field::Tracked).p-graph.p)<nearGate+20)lane={};
        if(!other && lane.line==line+1 && lane.dir && length>0){float dt=(now-lane.at)*.001f;
            float spread=std::min(4000.f,35+dt*6),reach=120+dt*125;
            float centre=std::clamp(dt>3 && std::isfinite(scheduleChain)?scheduleChain:lane.chain+lane.dir*lane.mps*std::min(dt,70.f),0.f,length);
            RailBand search{centre,std::max(0.f,lane.chain-reach),std::min(length,lane.chain+reach),spread,std::max(10.f,sigma),raw,course,on.s>=0 && on.dir?on.dir:lane.dir};
            auto m=band(search);if(m.s>=0){float noise=std::max(9.f,sigma)+std::sqrt(m.lateral2)/6;
                float gain=spread*spread/(spread*spread+noise*noise);
                if(gain>=.01f){on=m;on.s=std::clamp(centre+gain*(m.s-centre),search.lo,search.hi);fit=true;}else fit=false;}
        }
        if(!other && fit && std::isfinite(velocity)){lane.observe(line+1,on.s,on.lateral2,on.dir,velocity,true,now,INFINITY);
            if(lane.line==line+1 && lane.at==now){held=project(on.s,lane.dir,lane.mps,field::Coasting);rail=true;}}
        // Keep a display-only rail point when a wide network match later loses support.
        if(verified || (!fit && graph.edge>=0 && graph.state==field::Coasting)){held=graph;rail=true;}
    }
    // Only the unbound map uses the network proposal or its last known point.
    template<class Project> Result railPoint(uint32_t now,int line,float length,field::Pose graph,Location live,Project project)const{
        if(foot)return {true,stationPose,{},"station",false};
        if(graph.edge>=0 && graph.state!=field::Free)return {true,graph,live,"track",graph.state==field::Coasting};
        auto along=lane.predict(line+1,now,length);
        if(along.ok){
            auto p=project(along.chain,along.dir,along.speed,along.speedKnown?field::Coasting:field::Stale);
            return {true,p,{along.chain,along.dir,0},along.speedKnown?"rail-projection":"rail-hold",along.speedKnown};}
        if(rail){auto p=held;p.v=0;p.state=field::Stale;return {true,p,{},"rail-hold",false};}
        return {};
    }
};
}
