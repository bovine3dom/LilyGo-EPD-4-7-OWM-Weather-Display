// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "station_gate.hpp"
#include <algorithm>
#include <cstring>

namespace ridebook {
struct Position {uint32_t utc=0;float chain=-1;int dir=0;uint32_t stationOnly=0;float spread=0,mps=NAN;};
struct Trail {
    // All distances come from dated receiver fixes on the railway, before marker prediction.
    static constexpr unsigned Limit=24;
    Position first,last,points[Limit]{};unsigned n=0;
    float fastFrom=NAN;uint64_t passed=0;
    void interrupt(){first=last={};fastFrom=NAN;}
    bool moving()const{return first.utc && last.utc-first.utc>=20 && (last.chain-first.chain)*last.dir>=400;}
    bool sample(Position p,float kmh,const Anchor* anchors,unsigned stations){
        if(!p.utc || p.stationOnly || !p.dir || kmh<12){interrupt();return false;}
        if(last.utc && p.utc==last.utc)return false;
        if(!last.utc || p.utc<last.utc || p.utc-last.utc>3 || last.dir!=p.dir || (p.chain-last.chain)*p.dir < -15){
            first=p;fastFrom=NAN;
        }
        last=p;
        bool agreed=p.utc-first.utc>=2 && (p.chain-first.chain)*p.dir>=40;
        if(agreed && (!n || (p.utc>=points[n-1].utc+45 &&
            (std::fabs(p.chain-points[n-1].chain)>=250 || p.utc-points[n-1].utc>=120)))){
            if(n==Limit){unsigned drop=1;
                // Keep the first fix and eight recent checkpoints. Thin the densest older interval.
                for(unsigned j=2;j<n-8;++j)if(points[j+1].utc-points[j-1].utc<points[drop+1].utc-points[drop-1].utc)drop=j;
                std::memmove(points+drop,points+drop+1,(n-drop-1)*sizeof(Position));--n;}
            points[n++]=p;
        }
        // A station bypass permanently excludes a stopping service. Require
        // the three-sigma interval to fit inside one side of the crossing.
        // Keep broader points in the timed trail for ordinary likelihoods.
        constexpr float side=400;
        if(kmh<36 || !(6*p.spread<side)){fastFrom=NAN;return false;}
        if(!std::isfinite(fastFrom))fastFrom=p.chain;
        auto was=passed;
        for(unsigned i=0;i<stations;++i){
            float s=anchors[i].chain;
            if((s-fastFrom)*p.dir>=side && (p.chain-s)*p.dir>=side)passed|=uint64_t(1)<<i;
        }
        return was!=passed;
    }
};
}
