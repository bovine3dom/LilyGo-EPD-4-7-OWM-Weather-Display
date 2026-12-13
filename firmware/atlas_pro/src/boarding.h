// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "boarding_index.h"
#include "through_ride.h"
#include <cstdio>
#include <climits>
#include "field_trips.h"
#include "../../../tools/ridebook/station_places.hpp"
#include "../../../tools/ridebook/tunnel_forecast.hpp"

namespace badge::boarding {
constexpr unsigned Count=sizeof(Site)/sizeof(*Site);
static_assert(Count==sizeof(Sections)/sizeof(*Sections));
// The field names use Latin-1. The keyboard supplies plain, lower-case searches.
// Preserve the station rank inside a match class. An exact Giswil search
// must put it ahead of a more frequent Hergiswil service.
inline unsigned matchClass(const char* name,const char* query){
    if(!*query)return 1;
    unsigned best=0;
    for(bool spaces:{false,true}){
        char folded[66];
        unsigned out=0;
        for(const unsigned char* s=(const unsigned char*)name;*s && out<63;++s){
            unsigned c=*s;
            if(c>=192){const char* latin="aaaaaaaceeeeiiiidnoooooxouuuuypsaaaaaaaceeeeiiiidnoooooxouuuuypy";
                if(c==223)folded[out++]='s';
                c=latin[c-192];}
            if(c>='A' && c<='Z')c+='a'-'A';
            if((c>='a' && c<='z') || (c>='0' && c<='9') || c==' ')folded[out++]=char(c);
            else if(spaces)folded[out++]=' ';
        }
        folded[out]=0;
        if(!std::strcmp(folded,query))return 3;
        if(auto at=std::strstr(folded,query))best=std::max(best,at==folded?2u:1u);
    }
    return best;
}
using Relation=ridebook::Relation;
using Choice=ridebook::StationHint;
struct Departure:Choice {
    uint32_t dep,arr;char train[32];uint32_t departureClock,to;
    unsigned score,previous;uint32_t left;
    unsigned coverage;float routeCost;
};
class Directory {
    using Place=ridebook::Anchor;
    const FieldTrips& lines;
    const ridebook::StationPlaces& sites;
    bool reaches[Count]{};
    through::Index continuations;
    static bool near(Place x,Place y){
        float a=x.east-y.east,b=x.north-y.north;
        return x.id==y.id || a*a+b*b<=350.f*350.f;
    }
    void offer(const Departure& row){
        unsigned i=0;
        for(;i<n;++i){auto& old=rows[i];
            if(old.dep==row.dep && old.arr==row.arr && old.to==row.to && !strcmp(row.train,old.train)){
                // Pick the more plausible path for this departure. On
                // equal evidence keep the section with the longer approach.
                if(row.routeCost<old.routeCost || (row.routeCost==old.routeCost && row.coverage>old.coverage))old=row;
                return;
            }
            if(row.score<old.score || (row.score==old.score && row.dep<old.dep))break;}
        if(i==Limit)return;
        if(n<Limit)++n;
        for(unsigned j=n-1;j>i;--j)rows[j]=rows[j-1];
        rows[i]=row;
    }
    // Enumerate only connected portions of this departure. Read the
    // shared stop patterns here. Open a successor timetable at handover.
    bool extend(Departure& row,unsigned code,unsigned day,uint32_t at,unsigned start,unsigned end){
        auto& path=row.onward;
        if(path.n==path.Limit)return false;
        bool offered=false;
        continuations.each(code,day,[&](uint16_t next,unsigned shift,const uint8_t* list){
            if(next==unsigned(row.line*2048+row.key.run))return;
            for(unsigned i=0;i<path.n;++i)if(path.run[i]==next)return;
            unsigned to=Count,call=0;uint32_t arrival=0;
            for(unsigned i=1;i<=*list;++i){
                auto p=list+1+8*(i-1);uint32_t id=val<uint32_t>(p);
                if(!id)continue;
                id=sites.canonical(id);
                unsigned k=0;while(k<Count && point(k).id!=id)++k;
                if(k==Count || k==start)continue;
                reaches[k]=true;
                if(end==Count || near(point(k),point(end))){
                    call=i;to=k;arrival=at+val<uint32_t>(p+4);
                    if(end!=Count)break;
                }
            }
            path.run[path.n]=next;
            path.midnight|=shift<<path.n;++path.n;
            auto last=list+1+8*(*list-1);
            bool further=(end==Count || !call) &&
                extend(row,next,day+shift,at+val<uint32_t>(last+4),start,end);
            if(call && !further){
                path.end=call;row.to=to;row.arr=arrival;offer(row);
            }
            offered|=further || call!=0;
            --path.n;path.midnight&=(1u<<path.n)-1;
        });
        return offered;
    }
    void table(int line,const ridebook::Timetable& tt,unsigned start,unsigned end,uint32_t now,Relation relation,unsigned delay){
        unsigned dest[ridebook::Timetable::MaxStations];bool src[ridebook::Timetable::MaxStations];
        for(unsigned i=0;i<tt.stations;++i){auto a=tt.anchors[i];a.id=sites.canonical(a.id);
            src[i]=near(a,point(start));dest[i]=Count;
            for(unsigned k=0;k<Count;++k)if((Sections[k]&(1u<<(line+1))) && point(k).id==a.id){dest[i]=k;break;}}
        const uint32_t from=now-4*3600,until=now+2*3600;
        tt.visitRuns(from,until,[&](ridebook::RunKey key,const ridebook::RunPlan& p){
            for(unsigned i=0;i<p.n;++i){
                if(!src[&p.stop(i)-tt.anchors] || (p.flags(i)&2))continue;
                const bool next=relation==Relation::Next,here=relation==Relation::Here;
                int64_t stamp=next?p.arr(i):p.dep(i);
                if(stamp<from || stamp>until)continue;
                // The rider identifies a passenger call. Passing points can split the
                // running clock inside a leg, but they never count as a passenger stop.
                unsigned board=i;
                if(next){
                    if(!i)continue;
                    do{--board;}while(board && (p.flags(board)&2));
                    if(p.flags(board)&2)continue;
                }
                unsigned target=board+1;
                while(target<p.n && (p.flags(target)&2))++target;
                if(target==p.n)continue;
                int64_t startTime=p.dep(board),limit=here?stamp:p.arr(target);
                if(!here && limit<=startTime)continue;
                // Here also permits waiting for a future train. Previous and
                // Next put the rider between the same two passenger calls.
                auto window=ridebook::DelayBand::choose(delay,int(now-limit),here?INT_MAX:int(now-startTime)+1);
                if(!window.valid())continue;
                unsigned last=board;
                for(unsigned j=next?i:i+1;j<p.n;++j){
                    if((p.flags(j)&2) || p.arr(j)+window.hi<=now)continue;
                    unsigned k=dest[&p.stop(j)-tt.anchors];if(k==Count || (k==start && j!=i))continue;
                    reaches[k]=true;
                    if(end==Count || near(point(k),point(end))){last=j;if(end!=Count)break;}
                }
                bool linked=line>=0 && (end==Count || last==board) && through::edition(line,tt);
                if(!linked && last==board)continue;
                Departure row{};row.key=key;row.line=line;row.board=board;row.end=linked?p.n-1:last;row.coverage=p.n;
                row.relation=relation;row.observed=now;row.call=i;
                row.dep=stamp;row.arr=p.arr(last);row.departureClock=p.clock(stamp);row.to=dest[&p.stop(last)-tt.anchors];
                row.previous=dest[&p.stop(board)-tt.anchors];row.left=p.clock(startTime);
                row.delay=window;row.lag=window.quantile(.5f);
                row.score=std::abs(int(now-stamp)-row.lag);
                for(unsigned j=board;j<row.end;++j)row.routeCost+=p.routeCost(j);
                std::snprintf(row.train,sizeof(row.train),"%.31s",tt.label(key.run));
                if(linked && extend(row,line*2048+key.run,through::day(key.date),p.publishedArr(p.n-1),start,end))continue;
                if(last!=board){row.end=last;offer(row);}
            }
        });
    }
public:
    static constexpr unsigned Limit=30;
    Departure rows[Limit]{};unsigned n=0;bool complete=true;
    Directory(const FieldTrips& f,const ridebook::StationPlaces& p):lines(f),sites(p){}
    Place point(unsigned k)const{return k<Count?sites.point(Site[k]):Place{};}
    const char* name(unsigned k)const{auto label=lines.station(point(k).id);return label?label:"?";}
    bool ready()const{return sites.checksum()==PlaceCRC && lines.count()>0;}
    unsigned search(const char* text,bool onward,uint16_t* out)const{
        if(!ready())return 0;
        unsigned found=0,exact=0,prefix=0;
        for(unsigned k=0;k<Count;++k)if(!onward || reaches[k]){
            unsigned quality=matchClass(name(k),text);if(!quality)continue;
            unsigned pos=quality==3?exact:quality==2?prefix:found;
            std::memmove(out+pos+1,out+pos,(found-pos)*sizeof(*out));out[pos]=k;
            ++found;exact+=quality==3;prefix+=quality>=2;
        }
        return found;
    }
    void scan(const uint8_t* pilot,size_t bytes,unsigned start,unsigned end,uint32_t now,Relation relation=Relation::Here,unsigned delay=0){
        n=0;complete=false;std::memset(reaches,0,sizeof(reaches));
        if(!ready() || start>=Count || end>Count || now<14400)return;
        complete=continuations.open();
        for(int i=-1;i<int(lines.count()) && i<31;++i)if(Sections[start]&(1u<<(i+1))){
            FieldTrips::Table side;
            if(lines.inspect(i,side,pilot,bytes))table(i,side.tt,start,end,now,relation,delay);else complete=false;
        }
    }
};
}
