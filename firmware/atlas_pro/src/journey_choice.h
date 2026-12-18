// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_journey.h"
#include "journey_input.h"

namespace badge::card {
// Restore a rider's explicit service constraint, never an old match score.
// Original recordings omit the call number. Resolve that omission from
// the dated service and the information available at the time of the tap.
class RecordedChoice {
    using Input=history::Input;
    static bool legacy(RideLookup& lookup,BoardPick& p,const Input& e){
        return lookup.journey(p.source,p.hit,[&](sd::StationCard& card,sd::Run run,int64_t zero){
            bool hinted=e.flags&16,here=p.relation==ridebook::Relation::Here;
            unsigned previous=0;int64_t left=0,best=INT64_MAX;bool found=false;
            for(unsigned i=0;i<run.count;++i){
                sd::Call c;if(!card.call(lookup,run,i,c))return false;
                if((c.flags&15)==5)continue;
                if(left && c.flags<16){
                    int64_t until=zero+c.arr;
                    if(hinted){
                        for(unsigned b=0;b<ridebook::DelayBand::Count;++b){
                            auto w=boarding::boardingWindow(b,p.observed,here,left,here?left:until);
                            if(!w.valid() || w.quantile(.5f)!=e.choice.delay)continue;
                            // Old Here reports can fit several future calls.
                            // In that case retain just the train selection.
                            if(found){p.delay={};return true;}
                            p.delay=w;p.hit.seq=previous;p.hit.delta=e.choice.delay;
                            p.call=p.relation==ridebook::Relation::Next?i-previous:0;found=true;
                        }
                    }else{
                        // This chooses the timetable window to read, not
                        // a station observation or an inferred delay.
                        auto distance=std::max<int64_t>({left-e.utc,e.utc-until,0});
                        if(distance<best){best=distance;p.hit.seq=previous;found=true;}
                    }
                }
                previous=i;left=c.flags<16?zero+c.dep:0;
            }
            return found;
        });
    }
public:
    static bool apply(CardJourney& j,RideFiles files,const Input& e,bool& incomplete){
        auto& k=e.choice;incomplete=false;
        if(e.kind!=Input::Rider || !(e.flags&1) || k.table<0 || !k.day || !*j.edition)return false;
        const bool old=k.sequence==UINT32_MAX;
        if(!old && (k.sequence>UINT16_MAX || k.edition!=ridebook::record_crc((const uint8_t*)j.edition,64)))return false;
        BoardPick p;p.source=k.table;p.hit.key={k.run,int32_t(k.day)};
        if(!(e.flags&16) && !j.manual){
            for(unsigned i=0;i<j.page.n;++i){
                auto& t=j.page.trains[i];
                if(t.source==p.source && sd::same(t.match.at.key,p.hit.key) && (old || t.match.at.seq==k.sequence))
                    return j.select(i+CardJourney::FirstTrain,e.when);
            }
        }
        if(!j.search.begin(files))return false;
        if(e.flags&16){
            if(k.relation<0 || k.relation>2 || e.age==UINT32_MAX || e.utc<=e.age/1000)return false;
            p.observed=e.utc-e.age/1000;p.relation=ridebook::Relation(k.relation);
            if(!old){
                p.call=k.call;p.delay={k.lower,k.centre,k.until,k.left/32767.f};p.hit.delta=k.delay;
                if(!p.delay.valid() || k.centre<k.lower || k.centre>k.until || k.left<0 || p.call>UINT16_MAX)return false;
            }
        }
        if(old){
            if(!legacy(j.search,p,e)){
                if(!(e.flags&16))return false;
                auto train=e;train.flags=1;
                if(!legacy(j.search,p,train))return false;
            }
        }else p.hit.seq=k.sequence;
        if(e.flags&16){
            if(p.delay.valid())return j.fromStation(files,p,int64_t(e.utc)*1000,e.when);
            incomplete=true;
        }
        CardTrain train;
        return j.search.board(p.source,p.hit,train) && j.pin(files,train,e.when,nullptr);
    }
};
}
