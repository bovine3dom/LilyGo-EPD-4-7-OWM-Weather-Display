// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_passage.h"

namespace badge::card {
// This scratch space belongs to the PSRAM journey. A new search can change
// either the clock or its weights while the rider reads a different page.
class ProjectedCalls {
    static constexpr unsigned Slots=ridebook::Timetable::MaxStations, Paths=4*ridebook::MotionLaw::Cells;
    struct Sample {ridebook::CallTimes times[Slots];float mass;};
    Sample samples[Paths];
    unsigned n=0,version=0;
    uint32_t updated=0;
    ridebook::RunKey key;
    ridebook::CallTimes medians[Slots];
    uint32_t median(unsigned i,uint32_t ridebook::CallTimes::*which)const{
        uint8_t order[Paths];unsigned used=0;float mass=0;
        auto stamp=[&](unsigned j){return samples[j].times[i].*which;};
        for(unsigned j=0;j<n;++j)if(stamp(j)){order[used++]=j;mass+=samples[j].mass;}
        std::sort(order,order+used,[&](unsigned a,unsigned b){return stamp(a)<stamp(b);});
        float c=0;
        for(unsigned j=0;j<used;++j){c+=samples[order[j]].mass;if(c>=mass*.5f)return stamp(order[j]);}
        return 0;
    }
public:
    int next=-1,previous=-1;
    bool platform=false;
    unsigned first=0,count=0;
    float chain=0;
    ridebook::CallTimes at(unsigned seq)const{return seq-first<count?medians[seq-first]:ridebook::CallTimes{};}
    void update(CardPassage& path,uint32_t now){
        next=previous=-1;platform=false;
        auto f=path.forecast(now);
        if(!f.ok || path.diverted()){count=0;return;}
        auto q=path.active().plan();chain=f.chain;
        // Use the displayed median to find the interval. A trajectory's
        // next field refers to the following stop during a platform wait.
        // A dwell has an uncertain stopping point. Use the call identity,
        // with chain distance to disambiguate repeat visits on a loop.
        int last=-1;
        for(unsigned i=0;i<q.n;++i){
            if(q.flags(i)&2)continue;
            if(f.platform){
                if(q.stop(i).id==f.atStation && (next<0 || fabsf(q.stop(i).chain-chain)<fabsf(q.stop(next).chain-chain))){
                    next=i;previous=last;
                }
            }else if((q.stop(i).chain-chain)*f.dir>=0){next=i;previous=last;break;}
            last=i;
        }
        if(next<0)previous=last;
        if(next<0)next=previous;
        if(next<0){count=0;return;}
        platform=f.platform && f.atStation==q.stop(next).id;
        auto current=path.leader().key();
        if(count==q.n && version==path.revision() && first==path.firstCall() &&
           ridebook::sameRun(key,current) && now-updated<10000)return;
        version=path.revision();key=current;updated=now;first=path.firstCall();count=q.n;n=0;
        path.events(now,[&](float mass)->ridebook::CallTimes*{
            if(n>=Paths)return nullptr;
            auto& s=samples[n++];s.mass=mass;return s.times;
        });
        for(unsigned i=0;i<count;++i){
            medians[i]={median(i,&ridebook::CallTimes::arrival),median(i,&ridebook::CallTimes::departure)};
        }
    }
};
}
