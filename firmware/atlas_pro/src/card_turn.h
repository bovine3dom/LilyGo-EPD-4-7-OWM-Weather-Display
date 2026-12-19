// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_passage.h"
#include "../../../tools/ridebook/rail_turn.hpp"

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
        if(!s.valid())return Invalid;
        if(started && int32_t(s.start-last)<0)return Overlap;
        // A batched turn can predate radio reports already on the grid.
        // Insert it at measurement time. Preserve the radio suffix for the
        // GPS observation in the same reply, then rebuild on the new cells.
        bool reordered=path.rewindReception(s.end);
        Result result=NoPath;
        float gain[CardPassage::Limit];std::fill_n(gain,CardPassage::Limit,1.f);
        for(unsigned k=0;k<path.branches();++k){
            auto& b=path.branch(k);
            auto anchor=ridebook::measuredAnchor(b.tt,b.trip,b.anchor,s.end);
            if(!anchor.fix.utc && !b.trip.fromCall())continue;
            // A re-grid can give the same cell index a different meaning.
            // Preserve the interval for diagnosis instead of joining grids.
            if((anchor.fix.utc && int32_t(s.start-anchor.at)<0) ||
               (!anchor.fix.utc && b.trip.hint.clock(s.start)<1000ll*b.trip.hint.observed)){
                if(result!=Applied)result=CrossedAnchor;
                continue;
            }
            ridebook::TurnStart start;
            auto q=b.query(s.start);
            if(!q.valid() || !start.take(*q.density,b.trip.selected))continue;
            auto end=b.query(s.end);
            ridebook::PositionFactor factor(0);
            if(!end.valid() || !start.score(*end.density,s,law,Chord{path,k},factor))continue;
            // An identity likelihood must preserve the observation clock
            // and trip revision. A common non-unit gain still scores routes.
            bool identity=true;
            for(auto& row:factor.score.phase)for(float w:row)identity&=w==1;
            if(!identity)gain[k]=factor.apply(b.trip,anchor.fix.utc,s.end);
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
