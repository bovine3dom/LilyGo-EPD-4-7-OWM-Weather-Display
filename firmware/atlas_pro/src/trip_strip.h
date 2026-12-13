// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/ride_session.hpp"
#include <cstdio>
#include "../../../tools/ridebook/tunnel_forecast.hpp"
namespace badge {
// Round the magnitude once, before splitting hours and minutes. A
// forecast has the same units with or without a receiver observation.
inline void mapDelay(char (&out)[26],int seconds,const char* prefix){
    unsigned minutes=((seconds<0?0u-unsigned(seconds):unsigned(seconds))+30)/60;
    const char* side=seconds<0?"early":"late";
    if(minutes>=60)std::snprintf(out,sizeof(out),"%s%uh %02um %s",prefix,minutes/60,minutes%60,side);
    else if(minutes)std::snprintf(out,sizeof(out),"%s%um %s",prefix,minutes,side);
    else std::snprintf(out,sizeof(out),"%son time",prefix);
}
// A tunnel forecast can change this row. It leaves the recorder and candidate evidence unchanged.
class TripStrip {
    ridebook::RunKey key;int next=-1,estimate=0;uint32_t eventAt=0;bool terminal=false,hadEstimate=false;
public:
    void reset(){*this=TripStrip{};}
    void format(char (&out)[66],const ridebook::RideSession& s,const ridebook::Timetable& tt,uint32_t now,const ridebook::Forecast* model=nullptr,int nearby=-1){
        out[0]=0;auto ref=s.reference();bool provisional=ref.run<0 || (nearby>1 && s.selected.run<0 && !s.service.confirmed);
        // A rider can select a timed service before the first GPS fix.
        // Use the same row for the timetable, RF and measured forecasts.
        if(s.selected.run>=0 && model && model->ok){
            auto plan=tt.plan(ref);
            if(unsigned(model->next)<plan.n){
                if(!ridebook::sameRun(key,ref)){reset();key=ref;}
                bool end=model->platform && fabsf(model->chain-plan.stop(plan.n-1).chain)<1;
                return row(out,tt,ref,plan,plan.typical?"Usual: ":"",false,model->next,end,true,model->delay,"~");
            }
        }
        if(s.selected.run>=0 && (!s.started || !s.lastUtc || !tt.plan(ref).active(s.lastUtc) || !tt.covers(s.lastUtc))){
            reset();std::snprintf(out,sizeof(out),"Selected: %.31s",tt.label(ref.run));return;
        }
        if(!s.started || !s.lastUtc){reset();return;}
        if(!tt.covers(s.lastUtc)){reset();std::strcpy(out,tt.stations?"0 matches  Outside timetable dates":"Timetable unavailable");return;}
        auto p=s.freshPosition(now),query=s.pickerPosition(now);char lead[42]="";
        if(provisional){
            if(!query.utc){reset();if(nearby>0)std::snprintf(out,sizeof(out),"%d possible train%s",nearby,nearby==1?"":"s");
                else std::strcpy(out,"Waiting for a railway fix");
                return;}
            auto count=nearby>=0?unsigned(nearby):s.service.candidates;ref=s.displayTrain();
            std::snprintf(lead,sizeof(lead),"%s%u possible",tt.typical(s.lastUtc)?"Usual: ":p.utc?"":"Last: ",unsigned(count));
            if(ref.run<0){reset();std::snprintf(out,sizeof(out),"%s train%s",lead,count==1?"":"s");return;}
            std::strcat(lead,"  Guess: ");
        }
        auto plan=tt.plan(ref);if(!plan.active(s.lastUtc)){reset();return;}
        if(plan.typical && !provisional)std::strcpy(lead,"Usual: ");
        if(!ridebook::sameRun(key,ref)){reset();key=ref;}
        ridebook::Event e{};int k=s.lastTimedCall(plan,e),seconds=0;
        if(k>=0 && e.utc!=eventAt){eventAt=e.utc;next=k+1;terminal=false;hadEstimate=false;}
        int from=std::max(k,0);auto leg=plan.at(query,unsigned(from),true);
        if(leg.phase!=ridebook::Phase::Unknown){
            for(unsigned j=unsigned(from);j<plan.n;++j)if(plan.stop(j).id==leg.toward){
                next=int(j);terminal=false;
                if(leg.phase==ridebook::Phase::Platform && (j==0 || k==int(j)))++next;
                break;
            }
        }
        // Passing points can time a leg; only passenger stops belong in the next-stop field.
        while(next>=0 && unsigned(next)<plan.n && (plan.flags(next)&2))++next;
        if(next>=int(plan.n)){next=int(plan.n)-1;while(next>=0 && (plan.flags(next)&2))--next;terminal=true;}
        auto at=plan.at(p,unsigned(from));const char* prefix="";bool valid=true;
        if(at.phase==ridebook::Phase::Between){seconds=at.seconds;prefix="~";estimate=seconds;hadEstimate=true;}
        else if(s.comparisonFor(plan,e,seconds)){prefix="last ";}
        else if(hadEstimate){seconds=estimate;prefix="last ~";}
        else if(!p.utc && (at=plan.at(query,unsigned(from))).phase==ridebook::Phase::Between){seconds=at.seconds;prefix="last ~";}
        else valid=false;
        int shownNext=next;bool shownTerminal=terminal;
        if(model && model->ok && model->next>=0 && unsigned(model->next)<plan.n){
            shownNext=model->next;shownTerminal=model->platform && fabsf(model->chain-plan.stop(plan.n-1).chain)<1;
            valid=true;seconds=model->delay;prefix="~";
        }
        row(out,tt,ref,plan,lead,provisional,shownNext,shownTerminal,valid,seconds,prefix);
    }
private:
    static void row(char (&out)[66],const ridebook::Timetable& tt,ridebook::RunKey ref,const ridebook::RunPlan& plan,
                    const char* lead,bool provisional,int shownNext,bool shownTerminal,bool valid,int seconds,const char* prefix){
        char delay[26]="delay --";
        if(valid)mapDelay(delay,seconds,prefix);
        char clock[14]="--:--";const char* stop="Next stop --";
        if(shownNext>=0){auto c=plan.clock(plan.arr(shownNext));std::snprintf(clock,sizeof(clock),"%s%02u:%02u",
            plan.flags(shownNext)&1?"~":"",unsigned(c/3600),unsigned(c/60%60));stop=tt.name(plan.stop(shownNext).id);}
        const char* label=tt.label(ref.run);const char* sep=shownTerminal?"  at ":"  > ";
        // Prefer the public train number if a future feed supplies a very long line label.
        if(std::strlen(label)>19){auto space=std::strrchr(label,' ');if(space && space[1])label=space+1;}
        int used=std::min<int>(19,std::strlen(label));int room=63-used-int(std::strlen(lead)+std::strlen(sep)+std::strlen(clock)+std::strlen(delay))-4;
        unsigned cells=0;
        auto put=[&](const char* text,unsigned max=63){unsigned n=std::min<unsigned>({unsigned(std::strlen(text)),max,63-cells});
            std::memcpy(out+cells,text,n);cells+=n;out[cells]=0;};
        put(lead);put(label,used);if(room<5 && provisional)return;
        put(sep);put(stop,std::max(0,room));put("  ");put(clock);put("  ");put(delay);
    }
};
}
