// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"
#include "journey_window.h"

namespace badge::history {
// Locate the passenger calls that surround the recorded part of the trip.
// A service can start before boarding or continue well past the change.
// Read only the chosen name from each dictionary, even on a long route.
struct Bookends {
    struct Calls {
        int board=-1,alight=-1;
        int64_t boardTime=0,alightTime=0;
        void visit(unsigned seq,int64_t arrival,int64_t departure,const Leg& leg){
            // The picker records the departure side of the selected interval,
            // including Previous and Next. Older logs only supply a tap time.
            if(board<0 || (leg.sequence!=UINT32_MAX?seq==leg.sequence:departure<=leg.utc)){
                board=seq;boardTime=departure;
            }
            if(arrival<=leg.until){alight=seq;alightTime=arrival;}
        }
    };
    static Station station(card::RideLookup& read,uint32_t edition,const Leg& leg,bool origin){
        if(!leg.known() || leg.day>INT32_MAX || (leg.sequence!=UINT32_MAX && leg.edition!=edition))return {};
        card::CardTrain t;t.source=leg.table;t.match.at.key={leg.run,int32_t(leg.day)};
        auto table=read.timetable(t.source);
        unsigned day=0;bool runs=false;
        if(!table || !table->run(read,leg.run,t.run) || t.run.count<2 || !table->maskDay(leg.day,day) ||
           !table->scheduled(read,day,t.run.mask,runs) || !runs)return {};
        int64_t base=table->dayZero(leg.day)+leg.lag;
        Calls calls;
        for(unsigned i=0;i<t.run.count;++i){
            card::sd::Call call;
            if(!table->call(read,t.run,i,call))return {};
            if((call.flags&15)==5)continue;
            calls.visit(i,base+call.arr,base+call.dep,leg);
        }
        if(leg.sequence!=UINT32_MAX && unsigned(calls.board)!=leg.sequence)return {};
        int i=origin?calls.board:calls.alight;
        auto utc=origin?calls.boardTime:calls.alightTime;
        if(i<0 || utc<=0 || utc>UINT32_MAX || (!origin && i<=calls.board))return {};
        ridebook::DatedCall call;card::StopName name;uint32_t site;
        if(!read.readCall(t,i,name,call,site))return {};
        Station result;memcpy(result.name,name.name,sizeof(result.name));
        result.lat=name.lat;result.lon=name.lon;result.source=Station::Timetable;
        result.utc=utc;result.tick=leg.at(utc);return result;
    }
    static Window resolve(const Edges& log,card::RideLookup& read,uint32_t edition,Window measured={}){
        auto a=station(read,edition,log.origin(),true),b=station(read,edition,log.last,false);
        // Use the time of a real visit in preference to the published time.
        // A lone intermediate measurement need not mark either end of a trip.
        auto choose=[](Station& s,const Station& visit,bool beyond){
            if(visit.valid() && (!s.valid() || beyond || !strcmp(s.name,visit.name)))s=visit;
        };
        // A rider can select a train several calls after boarding. The
        // published time can also precede a delayed arrival at the last stop.
        choose(a,measured.from,measured.from.utc<a.utc);
        choose(b,measured.to,measured.to.utc>b.utc);
        Window w{a,b};
        if(!w.valid())return measured.valid()?measured:Window{};
        // Clamp to the available receiver clock. In particular a recording
        // that begins on the train has no earlier platform evidence to play.
        if(log.dated){
            if(int32_t(w.from.tick-log.begin)<0)w.from.tick=log.begin;
            if(int32_t(w.to.tick-log.end)>0)w.to.tick=log.end;
        }
        return w.valid()?w:Window{};
    }
};
}
