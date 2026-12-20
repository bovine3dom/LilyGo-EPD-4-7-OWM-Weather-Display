// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_passage.h"
#include "../../../tools/ridebook/rail_activity.hpp"

namespace badge::card {
// Replay-only adapter. Use the same SD curves, branches, clock and position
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
    template<class Score> Result condition(CardPassage& path,const ridebook::TurnObservation& s,bool partial,Score score){
        if(!s.valid())return Invalid;
        if(started && int32_t(s.start-last)<0)return Overlap;
        // A batched turn can predate radio reports already on the grid.
        // Insert it at measurement time. Preserve the radio suffix for the
        // GPS observation in the same reply, then rebuild on the new cells.
        bool reordered=path.rewindReception(s.end);
        Result result=NoPath;
        float gain[CardPassage::Limit]{};
        for(unsigned k=0;k<path.branches();++k){
            auto& b=path.branch(k);
            auto anchor=ridebook::measuredAnchor(b.tt,b.trip,b.anchor,s.end);
            if(!anchor.fix.utc && !b.trip.fromCall())continue;
            // A re-grid can give the same cell index a different meaning.
            // Preserve the interval for diagnosis instead of joining grids.
            auto start=s.start;
            if(partial && anchor.fix.utc && int32_t(start-anchor.at)<0 && int32_t(s.end-anchor.at)>0)start=anchor.at;
            if((anchor.fix.utc && int32_t(start-anchor.at)<0) ||
               (!anchor.fix.utc && b.trip.hint.clock(start)<1000ll*b.trip.hint.observed)){
                if(result!=Applied)result=CrossedAnchor;
                continue;
            }
            ridebook::PositionFactor factor(0);
            if(!score(b,k,factor,start))continue;
            // An identity likelihood must preserve the observation clock
            // and trip revision. A common non-unit gain still scores routes.
            bool identity=true;
            for(auto& row:factor.score.phase)for(float w:row)identity&=w==1;
            gain[k]=identity?1.f:factor.apply(b.trip,anchor.fix.utc,s.end);
            result=Applied;
        }
        if(result==Applied){
            path.signalGain(gain,RouteAudit::Turn,{s.end});
            last=s.end;started=true;
        }
        if(reordered)path.replayReception();
        return result;
    }
};
}
