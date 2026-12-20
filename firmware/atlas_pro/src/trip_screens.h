// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "touch_ui.h"
#include "journey_window.h"
#include "world_zones.h"
#include "../../../tools/ridebook/ride_session.hpp"
#include "../../../tools/ridebook/journal.hpp"
#include "../../../tools/ridebook/picker_ends.hpp"
#include <cstdio>
#include <ctime>

namespace badge {
struct Face {const uint8_t* ascii=nullptr;const uint8_t* extra=nullptr;};
// 540 x 960 logical pixels in the panel's native 960 x 540 plane. A set bit is ink.
struct CardInk {
    uint8_t* fb;Face faces[3];
    void clear(){std::memset(fb,0,64800);}
    void pixel(int x,int y){fb[(539-x)*120+(y>>3)]|=128>>(y&7);}
    void box(int x,int y,int w,int h){
        if(x<0 || w<1 || x>540-w || y<0 || h<1 || y>960-h)return;
        for(int i=x;i<x+w;++i)for(int j=y;j<y+h;++j)pixel(i,j);
    }
    const uint8_t* glyph(unsigned c,int h)const{
        const auto& f=faces[(h-16)/8];static const uint8_t latin[]={196,214,220,228,246,252,233,232};
        auto font=f.ascii;unsigned g='?'-32;if(c>=32 && c<127)g=c-32;
        else for(unsigned k=0;k<sizeof(latin);++k)if(c==latin[k] && f.extra){font=f.extra;g=k;break;}
        return font?font+g*(h/2)*h/8:nullptr;
    }
    void text(int x,int y,int h,const char* s,int right=508){
        int w=h/2;if(x<0 || y<0 || y+h>960 || right>540 || !(h==16 || h==24 || h==32))return;
        for(;*s && x+w<=right;++s,x+=w){
            auto bits=glyph(uint8_t(*s),h);if(!bits)continue;
            for(int j=0;j<h;++j)for(int i=0;i<w;++i){
                int bit=j*w+i;if(bits[bit/8]&(128>>(bit&7)))pixel(x+i,y+j);
            }
        }
    }
};
template<class C> void outline(C& c,HitRect r,int thick=2){
    c.box(r.x,r.y,r.w,thick);c.box(r.x,r.y+r.h-thick,r.w,thick);c.box(r.x,r.y,thick,r.h);c.box(r.x+r.w-thick,r.y,thick,r.h);
}
template<class C> void header(C& c,const char* title,bool back=true){
    c.clear();c.text(32,26,16,"FIELD ATLAS");c.text(32,54,32,title);c.box(32,104,476,2);
    if(back){outline(c,Back);c.text(468,46,32,"<");}
}
template<class C> void foot(C& c,const char* first,const char* second){
    c.box(32,846,476,2);c.text(32,866,24,first);c.text(32,912,16,second);
}
template<class C> void drawMenu(C& c,Choice focus,unsigned light=0,bool replay=false,bool savedReplay=false){
    bool settings=focus>=Choice::Phone;
    if(settings)header(c,"Settings");else{
    header(c,"Main menu",false);outline(c,Less,focus==Choice::Dim?5:2);outline(c,More,focus==Choice::Bright?5:2);
    c.text(337,46,32,"-");c.text(471,46,32,"+");
    // A small sun and three level bars. Controls stay in the header across changes.
    c.box(405,45,12,12);c.box(409,37,4,5);c.box(409,60,4,5);c.box(397,49,5,4);c.box(420,49,5,4);
    for(unsigned i=0;i<3;++i){HitRect r{390+int(i)*15,72,11,7};if(i<light)c.box(r.x,r.y,r.w,r.h);else outline(c,r,1);}
    c.text(32,122,16,"MAPS");c.text(32,379,16,"RIDE");c.text(32,638,16,"TOOLS");
    }
    const char* names[]={"Zoom map","Overview map","Terrain map","Endurance map","Trip details","Matching trains",savedReplay?"Replay controls":"Saved rides","Reset trip",
                         "Position evidence","Settings","Power off","","","Bluetooth","Date & time",savedReplay?"Stop replay":"Walensee replay",
#ifdef H752_EUROPE
                         "Sources","USB drive"
#else
                         "Battery test","Sources"
#endif
    };
    static_assert(sizeof(names)/sizeof(*names)==unsigned(Choice::Count));
    unsigned end=unsigned(settings?Choice::Count:Choice::Dim);
    for(unsigned i=settings?unsigned(Choice::Phone):0;i<end;++i){
        auto r=menuRow(i);int cy=r.y+r.h/2;if(i==unsigned(focus)){
            outline(c,r);
            for(int j=0;j<9;++j)c.box(48+j,cy-9+j,1,18-2*j);
        }
        c.text(82,cy-12,24,names[i]);
        if(i==unsigned(Choice::Replay)){outline(c,{438,cy-12,46,24});c.box(replay?463:442,cy-8,17,16);}
    }
    if(!settings)for(int i=-24;i<=24;++i){int w=1+int(10*expf(-.009f*i*i));c.box(459+i,700-w,1,2*w+1);}
    c.text(32,924,16,"Tap S3: next    Hold S3: open    BOOT: sleep");
}
enum class DrivePage {Connect,Replay,Busy,Ready,Failed,Read,Write,StartError};
template<class C> void drawDrive(C& c,DrivePage state){
    bool active=state==DrivePage::Read || state==DrivePage::Write;
    bool error=state==DrivePage::StartError;
    header(c,"USB drive",!active && !error);
    if(active || error){
        c.text(32,162,32,error?"USB connection failed":state==DrivePage::Write?"Read & write":"Read only");
        c.text(32,232,24,"Recording paused.");
        if(error){c.text(32,352,24,"Restarting the badge...");return;}
        c.box(32,320,476,1);
        c.text(32,366,24,"Eject Rail Atlas SD on the computer.");
        c.text(32,418,24,"Then unplug the cable if needed.");
        c.text(32,514,24,"The badge will restart.");
        return;
    }
    c.text(32,152,24,"Save this ride and pause recording.");
    c.text(32,208,24,"The computer can see the whole card,");
    c.text(32,244,24,"including your ride history.");
    c.box(32,320,476,1);
    bool ready=state==DrivePage::Ready;
    if(ready){
        c.text(32,364,24,"Read only: copy rides.");
        c.text(32,420,24,"Read & write: update the atlas.");
        c.text(32,524,24,"Eject the drive to restart the badge.");
        outline(c,Keep);c.text(86,695,24,"Read only");
        outline(c,SaveButton);c.text(316,695,24,"Read & write");
    }else{
        c.text(32,364,24,state==DrivePage::Connect?"Connect USB to a computer.":
            state==DrivePage::Replay?"Stop the replay in Settings.":
            state==DrivePage::Failed?"Check the card and try again.":"Waiting for the card...");
        if(state==DrivePage::Failed)c.text(32,420,24,"Your ride is still open.");
    }
    foot(c,"Tap S3: back",ready?"Hold S3: read only":"");
}
enum class OffPage {Battery,Usb,Unknown,SaveError,SwitchError};
template<class C> void drawPower(C& c,OffPage state){
    header(c,"Power off?");
    c.text(32,148,24,"Save the current ride and switch off.");
    c.text(32,201,24,"Start with the power key or USB.");
    bool battery=state==OffPage::Battery;
    const char* detail=battery?"Battery power":state==OffPage::Usb?"Unplug USB to power off.":
        state==OffPage::SaveError?"Save failed. Your ride is still open.":
        state==OffPage::SwitchError?"Power is still on.":"Checking the power source...";
    c.box(32,325,476,1);c.text(32,364,24,detail);
    if(state==OffPage::Usb)c.text(32,414,16,"To sleep while charging, tap BOOT.");
    outline(c,Keep);c.text(58,695,24,"Cancel");
    if(battery){outline(c,SaveButton);c.text(306,695,24,"Power off");}
    foot(c,"Tap S3: cancel",battery?"Hold S3 to save and switch off.":"Or touch Cancel to return to the menu.");
}
template<class C> void drawOff(C& c){
    header(c,"Powered off",false);
    c.text(32,204,24,"Power key or USB to start.");
}
// Display the published service-day clock, including 24:xx for a previous-day service.
inline void scheduleClock(char (&out)[12],uint32_t seconds){
    std::snprintf(out,sizeof(out),"%02u:%02u",unsigned(seconds/3600),unsigned(seconds/60%60));
}
template<class C> void drawTrains(C& c,const ridebook::Timetable& tt,const ridebook::TrainList& list,
                                 unsigned sheet,ridebook::RunKey selected,const char* context,bool fromMap=false,bool historical=false,bool typical=false,
                                 const ridebook::PickerEnds& ends=ridebook::PickerEnds{},ridebook::PickerRoute (*lookup)(ridebook::RunKey,const char*&)=nullptr,
                                 bool complete=true,bool allowSearch=true,bool transfer=false,bool between=false){
    header(c,between?"Between trains":typical?"Usual trains":"Matching trains");char status[64];
    if(allowSearch){outline(c,Find);c.text(314,50,24,"From / To",426);}
    if(selected.run>=0)std::snprintf(status,sizeof(status),"Following your selected train.");
    else if(list.total)std::snprintf(status,sizeof(status),"%u timetable match%s%s",list.total,list.total==1?"":"es",historical?" at the last GPS fix.":" for this ride.");
    c.text(32,132,16,!complete?"Some nearby timetables are unavailable.":list.total?status:context);
    bool manual=selected.run>=0;unsigned offset=1+unsigned(manual || transfer);
    unsigned total=list.rows(manual || transfer),pick=sheet%total,first=pick/5*5;
    for(unsigned i=first;i<std::min(total,first+5);++i){
        int y=184+int(i-first)*120;char desc[64],next[64]={},estimate[24]={};const char* title;const char* state="";
        if(!i){title=fromMap?"Back to map":"Back to trip";std::snprintf(desc,sizeof(desc),"%s",between?"Keep recording this connection.":manual?"Keep your selected train.":"Keep automatic identification.");}
        else if(i<offset && transfer){title=between?"Resume matching":"Change trains";std::snprintf(desc,sizeof(desc),"Match the next train automatically. Keep this trip.");}
        else if(i<offset){title="Use automatic";std::snprintf(desc,sizeof(desc),"Follow the GPS and measured stops.");}
        else if(i==offset+list.n){title=list.more()?"More matches":"First matches";
            std::snprintf(desc,sizeof(desc),"Showing matches %u to %u of %u.",list.skipped+1,list.skipped+list.n,list.total);}
        else{auto item=list.items[i-offset];title="";ridebook::PickerRoute service;char clock[12];
            if(lookup)service=lookup(item.key,title);
            else{title=tt.label(item.key.run);service=ends.route(tt,item.key,tt.plan(item.key));}
            if(item.minutes!=INT16_MIN){
                if(item.minutes)std::snprintf(estimate,sizeof(estimate),"Est. %d min %s",std::abs(int(item.minutes)),item.minutes>0?"late":"early");
                else std::snprintf(estimate,sizeof(estimate),"Est. on time");
            }
            if(*service.from.name){
                scheduleClock(clock,service.from.seconds);std::snprintf(desc,sizeof(desc),"%s%s  %s %.*s",clock,service.from.utc?" UTC":"",
                    service.from.whole?"From":"Mapped from",service.from.utc?34:38,service.from.name);
                scheduleClock(clock,service.to.seconds);std::snprintf(next,sizeof(next),"%s%s  %s %.*s",clock,service.to.utc?" UTC":"",
                    service.to.whole?"To":"Mapped to",(service.to.whole?38:31)-(service.to.utc?4:0),service.to.name);
            }else std::snprintf(desc,sizeof(desc),"Endpoint times unavailable.");
            state=ridebook::sameRun(item.key,selected)?"Selected":!manual && ridebook::sameRun(item.key,list.service.guess)?"Guess":"";}
        if(i==pick){c.box(30,y-4,480,2);c.box(30,y+82,480,2);c.box(30,y-4,2,88);c.box(508,y-4,2,88);}
        int x=492-int(std::strlen(estimate))*8,edge=*estimate?x-16:492;
        c.text(48,y+6,int(std::strlen(title))*12>edge-48?16:24,title,edge);
        if(*estimate)c.text(x,y+9,16,estimate,492);
        c.text(48,*next?y+37:y+46,16,desc);
        if(*next){int sx=500-8*int(std::strlen(state));c.text(48,y+58,16,next,sx-4);
            if(*state)c.text(sx,y+58,16,state,500);}
    }
    if(transfer && !between){outline(c,ConnectionButton);c.text(186,785,24,"Between trains");}
    char hint[64];
    if(total>5)std::snprintf(hint,sizeof(hint),"Page %u of %u.",pick/5+1,(total+4)/5);
    else std::snprintf(hint,sizeof(hint),"%s",between?"GPS recording continues.":manual?"A train is selected.":"Automatic matching continues.");
    foot(c,"Tap S3: next    Hold S3: select",hint);
}
inline void durationText(char (&b)[18],uint64_t ms);
struct MeasuredStops {
    static constexpr unsigned Slots=ridebook::RideMeter::Slots;
    ridebook::Visit visits[Slots]{};
    char names[Slots][40]{};
    unsigned n=0,excess=0;
    bool transferred=false;
    history::Window measured;
};
template<class C> void drawConfirm(C& c,const ridebook::RideSession& trip,const ridebook::Timetable& tt,uint32_t now,
                                   const char* cardTrain=nullptr,const MeasuredStops* stops=nullptr){
    bool started=trip.started;header(c,"Reset trip?");
    c.text(32,136,16,"CURRENT RIDE");
    const char* train=cardTrain?cardTrain:tt.label(trip.reference().run);const char* title=*train?train:started?"Ride in progress":"Waiting for GPS";
    c.text(32,166,std::strlen(title)>29?24:32,title);
    char line[52],elapsed[18];durationText(elapsed,trip.elapsed(now));ridebook::Visit open;
    unsigned n=stops?stops->n+stops->excess:trip.meter.visit_count+trip.meter.excess_visits+unsigned(trip.meter.current_stop(open));
    std::snprintf(line,sizeof(line),"%s    %u station stop%s",elapsed,n,n==1?"":"s");
    c.text(32,236,24,started?line:"The next GPS fix starts the clock.");
    c.box(32,379,476,1);c.text(32,414,16,"NEW TRIP");
    c.text(32,451,24,"Both choices keep your GPS position.");
    c.text(32,503,24,"Reset only skips Saved rides.");
    c.text(32,539,24,"The recording continues.");
    outline(c,Keep);outline(c,SaveButton);c.text(80,695,24,"Reset only");c.text(290,695,24,"Save and reset");
    foot(c,"Tap S3: cancel",started?"Hold S3 again to save and start a trip.":"Hold S3 again to start a trip.");
}
inline void durationText(char (&b)[18],uint64_t ms){
    uint32_t s=uint32_t(std::min<uint64_t>(ms/1000,UINT32_MAX));
    if(s>=360000)std::snprintf(b,sizeof(b),"%ud %uh",unsigned(s/86400),unsigned(s/3600%24));
    else if(s>=3600)std::snprintf(b,sizeof(b),"%uh %02um",unsigned(s/3600),unsigned(s/60%60));
    else if(s>=60)std::snprintf(b,sizeof(b),"%um %02us",unsigned(s/60),unsigned(s%60));
    else std::snprintf(b,sizeof(b),"%u s",unsigned(s));
}
template<class C> void metrics(C& c,uint64_t elapsed,uint64_t moving,uint64_t missing,const int (&q)[3],uint64_t between=0,bool fullLog=false){
    if(between){
        char d[18];durationText(d,between);c.text(32,354,16,"Between trains");c.text(200,354,16,d);
        missing-=std::min(between,missing);
    }
    c.box(32,264,476,1);const char* times[]={fullLog?"Full log":"Trip time","Moving","GPS gap"};uint64_t values[]={elapsed,moving,missing};
    constexpr int col[]={32,200,368};
    for(int i=0;i<3;++i){char d[18];durationText(d,values[i]);c.text(col[i],291,16,times[i]);c.text(col[i],322,24,d,col[i]+140);}
    c.box(32,382,476,1);c.text(32,408,16,"MOVING SPEED   km/h");
    const char* labels[]={"Median","90th pct.","95th pct."};
    for(int i=0;i<3;++i){char v[12]="--";if(q[i]>=0)std::snprintf(v,sizeof(v),"%d",q[i]);
        c.text(col[i],448,16,labels[i]);c.text(col[i],476,32,v,col[i]+140);}
}
template<class C,class Get> void dwellList(C& c,const ridebook::Timetable& tt,unsigned n,unsigned sheet,Get visit,const char* empty,unsigned excess=0,const MeasuredStops* stops=nullptr,const char (*names)[40]=nullptr){
    sheet%=ridebook::sheetsFor(n);const unsigned offset=sheet*ridebook::VisitRows;
    char title[60]="STATION STOPS";if(n>ridebook::VisitRows)std::snprintf(title,sizeof(title),"STATION STOPS    %u / %u",sheet+1,ridebook::sheetsFor(n));
    if(excess){auto len=std::strlen(title);std::snprintf(title+len,sizeof(title)-len,"    %u beyond list",excess);}
    c.box(32,548,476,1);c.text(32,573,16,title);
    if(!n)c.text(32,631,24,empty);
    bool partial=false;
    for(unsigned i=0;i<std::min(ridebook::VisitRows,n-offset);++i){
        auto v=visit(n-1-offset-i);char d[18],value[28];durationText(d,v.observed_ms());
        bool part=!v.arrival_seen || !v.departure_seen;partial|=part;
        std::snprintf(value,sizeof(value),"%s%s",d,part?"+":"");
        int x=508-12*int(std::strlen(value)),y=611+41*i;
        const char* station=names?names[n-1-offset-i]:stops?stops->names[n-1-offset-i]:tt.name(v.station);
        c.text(32,y,std::strlen(station)*12>unsigned(x-48)?16:24,station,x-16);c.text(x,y,24,value);
    }
    if(partial)c.text(32,818,16,"+  observed part of a stop");
}
template<class C> void drawTrip(C& c,const ridebook::RideSession& trip,const ridebook::Timetable& tt,
                                uint32_t now,Notice notice,unsigned sheet=0,const char* cardLine=nullptr,const char* cardTrain=nullptr,bool cardManual=false,const MeasuredStops* stops=nullptr,bool calls=false,uint64_t between=0,bool connecting=false){
    const auto& m=trip.meter;header(c,"Trip details");
    if(calls){outline(c,Find);c.text(338,50,24,"Calls",426);}
    bool typical=trip.reference().run>=0?tt.plan(trip.reference()).typical:tt.typical(trip.lastUtc);
    c.text(32,122,16,connecting?"CONNECTION":cardLine?(cardManual?"SELECTED TRAIN":"MEASURED STOPS"):typical?"USUAL PATTERN":trip.selected.run>=0?"SELECTED TRAIN":trip.service.run>=0 && !trip.service.confirmed?"LIKELY TRAIN":"TRAIN");char line[76]={},live[60]={},leg[66]={},matches[36];
    const char* name="";const char* detail=line;
    if(connecting){name="Between trains";detail="Tap the map footer to resume matching.";}
    else if(cardLine){name=cardTrain && *cardTrain?cardTrain:"Identifying train";std::snprintf(line,sizeof(line),"%.59s",cardLine);}
    else if(trip.selected.run>=0 && (!trip.started || !trip.lastUtc || !tt.covers(trip.lastUtc))){
        name=tt.label(trip.selected.run);detail="Waiting for a dated railway fix.";
    }else if(!trip.started){name="Waiting for GPS";detail="Recording starts with the first GPS fix.";}
    else if(!tt.stations){name="Timetable unavailable";detail="Trip time and speed are still recorded.";}
    else if(!trip.lastUtc){name="Waiting for GPS date";detail="Stop times come from the receiver.";}
    else if(!tt.covers(trip.lastUtc)){name="Outside timetable dates";detail="Stop measurements continue.";}
    else if(trip.reference().run>=0){
        auto describe=[](char (&out)[24],int sec){int mins=(std::abs(sec)+30)/60;
            if(mins)std::snprintf(out,sizeof(out),"%d min %s",mins,sec<0?"early":"late");
            else std::snprintf(out,sizeof(out),"on time");};
        name=tt.label(trip.reference().run);auto p=trip.progress(tt,now);char diff[24];
        if(p.phase==ridebook::Phase::Between){
            describe(diff,p.seconds);std::snprintf(live,sizeof(live),typical?"Usual: %s":"Est. %s",diff);
            char here[12],next[12];scheduleClock(here,p.hereClock+30);scheduleClock(next,p.nextClock);
            std::snprintf(leg,sizeof(leg),"Plan: ~%s here; %s %s",here,tt.name(p.toward),next);
            if(!typical && p.lower>=60)std::snprintf(line,sizeof(line),"Already past the next arrival time by %d min.",p.lower/60);
        }else if(p.phase==ridebook::Phase::Platform)std::snprintf(live,sizeof(live),"Near %s",tt.name(p.toward));
        else std::snprintf(live,sizeof(live),"%s",trip.freshPosition(now).utc?"No estimate for this leg":"Waiting for a route fix");
        ridebook::Event e;int sec;
        if(!typical && trip.lastComparison(tt,e,sec)){describe(diff,sec);std::snprintf(line,sizeof(line),"Last: %s %s, %s",e.departure?"left":"arrived at",tt.name(e.station),diff);}
    }else{
        char const* waiting="Waiting for a dated fix on the railway.";
        name="Identifying train";detail=waiting;
        if(trip.pickerPosition(now).utc){
            if(trip.service.candidates>1){
                std::snprintf(matches,sizeof(matches),"%u trains still fit",trip.service.candidates);name=matches;
                detail=trip.freshPosition(now).utc?"Matching continues as you ride.":"From the ride log. Waiting for the next fix.";
                if(trip.hasRange(now)){
                    int lo=trip.service.lowMinutes,hi=trip.service.highMinutes;
                    if(lo==hi && !lo)std::snprintf(live,sizeof(live),"Est. on time");
                    else if(lo==hi)std::snprintf(live,sizeof(live),"Est. %d min %s",std::abs(lo),lo>0?"late":"early");
                    else if(lo>=0)std::snprintf(live,sizeof(live),"Est. %d to %d min late",lo,hi);
                    else if(hi<=0)std::snprintf(live,sizeof(live),"Est. %d to %d min early",-hi,-lo);
                    else std::snprintf(live,sizeof(live),"Est. %d min early to %d min late",-lo,hi);
                    auto t=trip.service.estimateAt%86400;
                    std::snprintf(line,sizeof(line),"Across all matches at %02u:%02u:%02u UTC.",unsigned(t/3600),unsigned(t/60%60),unsigned(t%60));
                    detail=line;
                }
            }else if(trip.service.candidates){name="One possible train";detail="Waiting for movement along the railway.";}
            else detail=typical?"Watching for a regular weekday pattern.":"Watching for a matching service.";
        }
    }
    c.text(32,147,std::strlen(name)>29?24:32,name);
    if(*live)c.text(32,186,24,live);
    if(*leg)c.text(32,216,16,leg);
    if(!cardLine && typical && !*line && trip.reference().run>=0)detail="Compared with the stored weekday pattern.";
    if(*detail)c.text(32,*live?240:208,16,detail);
    uint64_t span=trip.elapsed(now);auto gap=trip.inGap?span-m.observed_ms:m.missing_ms();
    metrics(c,span,m.moving_ms,gap,{m.moving_quantile(50),m.moving_quantile(90),m.moving_quantile(95)},between);
    ridebook::Visit open;unsigned n=m.visit_count+unsigned(m.current_stop(open));
    if(stops)n=stops->n;
    dwellList(c,tt,n,sheet,[&](unsigned i){return stops?stops->visits[i]:i==m.visit_count?open:m.visits[i];},
              "Waiting for a station stop.",stops?stops->excess:m.excess_visits,stops);
    const char* status=notice==Notice::Saved?"Ride saved. New trip started.":notice==Notice::Failed?"Save failed. Your ride is still open.":
                       notice==Notice::Empty?"New trip ready.":connecting?"Train matching paused.":trip.inGap?"GPS gap. Waiting for a fix.":"Tap BOOT for sleep.";
    foot(c,n>ridebook::VisitRows?"Tap S3: menu   Hold S3: more stops":"Tap S3: main menu",status);
}
template<class C> void savedStations(C& c,const history::Window& w,const WorldZones* zones){
    char span[18];durationText(span,uint64_t(w.to.utc-w.from.utc)*1000);
    c.text(508-8*int(strlen(span)),121,16,span);
    c.box(40,179,3,39);
    for(int i=0;i<2;++i){
        auto& s=i?w.to:w.from;int y=173+51*i;
        if(i)c.box(35,y-6,13,13);else outline(c,{35,y-6,13,13});
        int zone=zones && (s.lat || s.lon)?zones->locate(s.lat*.00001,s.lon*.00001):-1;
        int shift=zones?zones->offset(zone,s.utc):WorldZones::Unknown;
        bool local=shift!=WorldZones::Unknown;
        time_t when=int64_t(s.utc)+(local?shift*60:0);tm date{};char text[32]{};
        if(gmtime_r(&when,&date)){
            auto at=text;if(s.source==history::Station::Timetable)*at++='~';
            std::strftime(at,sizeof(text)-1,local?"%d %b %H:%M":"%d %b %H:%MZ",&date);
        }
        int x=508-8*int(strlen(text)),limit=x-12;
        int height=int(strlen(s.name))*12<=limit-60?24:16;
        c.text(60,y-height/2,height,s.name,limit);c.text(x,y-8,16,text);
    }
}
template<class C> void drawSaved(C& c,const ridebook::SavedRide& ride,const ridebook::Timetable& tt,const char (*names)[40]=nullptr,bool playable=false,uint32_t betweenSeconds=0,
                                const history::Window* window=nullptr,const WorldZones* zones=nullptr){
    header(c,"Saved rides");
    if(playable){outline(c,Find);c.text(332,50,24,"Replay",426);}
    if(!ride.ok || !ride.count){
        c.text(32,168,32,ride.ok?"No saved rides yet":"History unavailable");
        c.text(32,228,24,ride.ok?"Use Reset trip to save a ride.":"Your current trip stays open.");
        foot(c,"Hold S3: main menu","");return;
    }
    auto p=ride.bytes;char label[32],line[62];ride.label(label);
    bool route=window && window->valid();
    std::snprintf(line,sizeof(line),"RIDE %u OF %u",ride.rank,ride.count);c.text(32,route?121:134,16,line);
    if(route)savedStations(c,*window,zones);
    else{
        c.text(32,164,std::strlen(label)>29?24:32,*label?label:"Train unidentified");
        uint64_t utc=ridebook::u64(p+12);time_t t=time_t(utc);tm start{};
        if(utc && uint64_t(t)==utc && gmtime_r(&t,&start))std::strftime(line,sizeof(line),"Started %d %b %Y at %H:%M UTC",&start);
        else std::snprintf(line,sizeof(line),"Start time unavailable");
        c.text(32,215,16,line);
    }
    uint64_t elapsed=ridebook::u32(p+36),observed=ridebook::u32(p+40);
    int q[3];for(int i=0;i<3;++i){auto v=ridebook::u16(p+52+2*i);q[i]=v==UINT16_MAX?-1:int(v);}
    metrics(c,elapsed*1000,uint64_t(ridebook::u32(p+44))*1000,(elapsed-std::min(elapsed,observed))*1000,q,uint64_t(betweenSeconds)*1000,route);
    dwellList(c,tt,ride.visits(),ride.sheet,[&](unsigned i){return ride.visit(i);},"No measured station stops.",ridebook::u16(p+58),nullptr,names);
    foot(c,"Tap S3: next    Hold S3: menu",route?"~ Estimated time    Statistics for the full log.":"Newest rides and stops appear first.");
}
}
