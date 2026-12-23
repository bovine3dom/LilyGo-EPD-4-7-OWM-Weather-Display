// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_passage.h"
#include "../../../tools/ridebook/rail_activity.hpp"

namespace badge::card {
// Live rolling scores and replayed turns use the same branches, clock and position
// cells as live GPS. A motion observation never creates a new position fix.
class CardTurn {
    uint32_t last=0;
    bool started=false;
public:
    ridebook::TurnModel model;
    struct Chord {
        const CardPassage& path;unsigned branch;
        ridebook::TurnModel::Direction operator()(float from,float to)const{
            auto a=path.trace({int(branch),1,0},from),b=path.trace({int(branch),1,0},to);
            if(a.state==field::Free || b.state==field::Free)return {NAN,NAN};
            // Subtract in the common chart, then convert the east component
            // to local metres. The Europe map has one reference parallel.
            float east=cosf(float(RailChart::latitude(a.p))*.01745329252f)/.680720869f;
            return {(b.p.x-a.p.x)*east,b.p.y-a.p.y};
        }
    };
    enum Result {Applied,NoPath,CrossedAnchor,Overlap,Invalid};
    Result observe(CardPassage& path,const ridebook::TurnObservation& s){
        return observe(path,s,model);
    }
    template<class Model> Result observe(CardPassage& path,const ridebook::TurnObservation& s,const Model& law){
        return condition(path,s,false,[&](auto& b,unsigned k,ridebook::PositionFactor& factor,uint32_t){
            ridebook::TurnStart start;
            auto q=b.query(s.start);
            if(!q.valid() || !start.take(*q.density,b.trip.selected))return false;
            auto end=b.query(s.end);
            return end.valid() && start.score(*end.density,s,law,Chord{path,k},factor);
        });
    }
    // The accelerometer observes speed at the end of the interval. Keep
    // the two-query turn buffers off the badge stack.
    Result rolling(CardPassage& path,const ridebook::TurnObservation& s,float value,
                   const ridebook::RollingNoise& noise={},uint32_t request=0,unsigned first=0){
        if(!std::isfinite(value) || fabsf(value)>1)return Invalid;
        return condition(path,s,true,[&](auto& b,unsigned,ridebook::PositionFactor& factor,uint32_t start){
            // A fix inside a block replaces the earlier grid. Only the
            // fraction after that fix can distinguish the new trajectories.
            float observed=value*(float(s.end-start)/(s.end-s.start));
            auto end=b.query(s.end);
            auto speeds=b.fusion.velocities();
            if(!end.valid() || !speeds)return false;
            return factor.cells(*end.density,b.trip.selected,[&](float,float,unsigned phase,int cell){
                return noise.ratio(observed,speeds->moment(phase,cell).mean);
            }) && factor.score.valid();
        },RouteAudit::Rolling,request,first);
    }
    // Joint replay. Use each three-second score once. Match the turn and
    // release evidence on the same trajectory BEFORE computing route odds.
    Result motion(CardPassage& path,const ridebook::TurnObservation& s,float rolling,bool gyro,
                  const ridebook::RollingNoise& noise={}){
        if(!std::isfinite(rolling) || fabsf(rolling)>1)return Invalid;
        if(!gyro)return this->rolling(path,s,rolling,noise);
        if(!rolling)return observe(path,s);
        return condition(path,s,false,[&](auto& b,unsigned k,ridebook::PositionFactor& factor,uint32_t){
            ridebook::TurnStart start;
            auto q=b.query(s.start);
            if(!q.valid() || !start.take(*q.density,b.trip.selected))return false;
            auto end=b.query(s.end);
            auto speeds=b.fusion.velocities();
            if(!end.valid() || !speeds)return false;
            ridebook::PositionFactor yaw(0);
            if(!start.score(*end.density,s,model,Chord{path,k},yaw))return false;
            return factor.cells(*end.density,b.trip.selected,[&](float,float,unsigned phase,int cell){
                float v=speeds->moment(phase,cell).mean;
                return yaw.score.phase[phase][cell]*noise.ratio(rolling,v);
            }) && factor.score.valid();
        });
    }
    Result activity(CardPassage& path,const ridebook::CarriageSample& s,const ridebook::ActivityNoise& model={}){
        if(!s.valid() || !(model.power>0))return Invalid;
        auto y=model.likelihood(s);
        return condition(path,s.span,true,[&](auto& b,unsigned,ridebook::PositionFactor& factor,uint32_t start){
            auto q=b.query(start);
            auto first=b.fusion.velocities();
            if(!q.valid() || !first)return false;
            bool present[2]{};
            for(unsigned i=0;i<q.density->n;++i)present[q.density->paths[i].alternate]=true;
            // Each query reuses the clock's scratch buffer. Pair speeds
            // on the SAME departure phase and motion rank at both times.
            auto from=*first;
            auto end=b.query(s.span.end);
            auto to=b.fusion.velocities();
            if(!end.valid() || !to)return false;
            // A re-anchor inside the interval preserves its vibration
            // evidence. Shorten its exposure and marginalise acceleration:
            // a speed change across different grids is not measurable.
            factor.weight=y.weight*float(s.span.end-start)/(s.span.end-s.span.start);
            return factor.cells(*end.density,b.trip.selected,[&](float,float,unsigned phase,int cell){
                auto final=to->moment(phase,cell);
                if(start!=s.span.start || !present[phase])return y.ratio(final.mean);
                return y.cell(from.moment(phase,cell),final);
            }) && factor.score.valid();
        });
    }
private:
    template<class Score> Result condition(CardPassage& path,const ridebook::TurnObservation& s,bool partial,Score score,
                                           RouteAudit::Source source=RouteAudit::Turn,uint32_t request=0,unsigned first=0){
        if(!s.valid())return Invalid;
        if(started && int32_t(s.start-last)<0)return Overlap;
        // A rewind trims the history a later GPS fix can replay, and a
        // repeated sky panel uses its compressed field. Check for actual
        // evidence first. An identity or crossed anchor must leave the
        // complete radio suffix intact.
        Result result=NoPath;
        auto measure=[&](bool probe){
            result=NoPath;
            bool changed=false;
            float gain[CardPassage::Limit]{};
            for(unsigned k=first;k<path.branches();++k){
                auto& b=path.branch(k);
                auto anchor=ridebook::measuredAnchor(b.tt,b.trip,b.anchor,s.end);
                if(!anchor.fix.utc && !b.trip.fromCall())continue;
                // A re-grid can give the same cell index a different meaning.
                auto start=s.start;
                if(partial && anchor.fix.utc && int32_t(start-anchor.at)<0 && int32_t(s.end-anchor.at)>0)start=anchor.at;
                if((anchor.fix.utc && int32_t(start-anchor.at)<0) ||
                   (!anchor.fix.utc && b.trip.hint.clock(start)<1000ll*b.trip.hint.observed)){
                    if(result!=Applied)result=CrossedAnchor;
                    continue;
                }
                ridebook::PositionFactor factor(0);
                if(!score(b,k,factor,start))continue;
                result=Applied;
                // A common non-unit gain still scores competing routes.
                bool identity=true;
                for(auto& row:factor.score.phase)for(float w:row)identity&=w==1;
                if(identity){gain[k]=1;continue;}
                if(probe)return true;
                gain[k]=factor.apply(b.trip,anchor.fix.utc,s.end);
                changed=true;
            }
            if(changed)path.signalGain(gain,source,{s.end,0,request});
            return changed;
        };
        bool late=path.currentReception() && int32_t(path.lag.reports[path.lag.n-1].at-s.end)>0;
        if(!late || measure(true)){
            bool reordered=late && path.rewindReception(s.end);
            measure(false);
            if(reordered)path.replayReception();
        }
        if(result==Applied){last=s.end;started=true;}
        return result;
    }
};
}
