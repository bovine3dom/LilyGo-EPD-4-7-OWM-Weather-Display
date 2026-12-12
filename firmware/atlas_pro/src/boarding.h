// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "boarding_index.h"
#include <cstdio>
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
enum class Relation {Previous,Here,Next};
struct Choice {
    ridebook::RunKey key{};int line=-2;unsigned board=0,end=0,call=0;
    Relation relation=Relation::Here;
    uint32_t observed=0;int lag=0;
};
// A rider choice gives a schedule prior. Never call RideSession::fix or open a measured stop here.
inline ridebook::Forecast projected(const ridebook::RunPlan& p,const Choice& c,int64_t unixMs){
    ridebook::Forecast m;
    unixMs-=int64_t(c.lag)*1000;m.delay=c.lag;
    if(c.board>=c.end || c.end>=p.n || unixMs<p.dep(c.board)*1000-7200000 || unixMs>p.arr(c.end)*1000+3600000)return m;
    m.dir=p.stop(c.end).chain>p.stop(c.board).chain?1:-1;
    for(unsigned i=c.board;i<=c.end;++i){
        if(i==c.end || unixMs<p.dep(i)*1000){
            m.platform=true;m.chain=p.stop(i).chain;m.atStation=p.stop(i).id;
        }else{
            auto duration=p.arr(i+1)-p.dep(i);if(unixMs>=p.arr(i+1)*1000)continue;
            if(duration<=0)return {};
            float from=p.stop(i).chain,span=m.dir*(p.stop(i+1).chain-from);
            auto step=ridebook::fullLeg(span,duration,(unixMs-1000*p.dep(i))*.001f,!(p.flags(i)&2),!(p.flags(i+1)&2));
            m.chain=from+m.dir*step.metres;m.speed=m.scheduleMps=step.mps;
        }
        m.next=std::min(i+1,c.end);while(unsigned(m.next)<c.end && p.flags(m.next)&2)++m.next;
        m.ok=true;return m;
    }
    return {};
}
struct Departure:Choice {
    uint32_t dep,arr;char train[32];uint32_t at,to;
    unsigned score,previous;uint32_t left;
};
class Directory {
    using Place=ridebook::Anchor;
    const FieldTrips& lines;
    const ridebook::StationPlaces& sites;
    bool reaches[Count]{};
    static bool near(Place x,Place y){
        float a=x.east-y.east,b=x.north-y.north;
        return x.id==y.id || a*a+b*b<=350.f*350.f;
    }
    void offer(Departure row){
        unsigned i=0;
        for(;i<n;++i){auto& old=rows[i];
            if(old.dep==row.dep && old.arr==row.arr && old.to==row.to && !strcmp(row.train,old.train))return;
            if(row.score<old.score || (row.score==old.score && row.dep<old.dep))break;}
        if(i==Limit)return;
        if(n<Limit)++n;
        for(unsigned j=n-1;j>i;--j)rows[j]=rows[j-1];
        rows[i]=row;
    }
    void table(int line,const ridebook::Timetable& tt,unsigned start,unsigned end,uint32_t now,Relation relation){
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
                if(!here && (startTime>now || now>limit+3600 || limit<=startTime))continue;
                unsigned last=board;
                for(unsigned j=next?i:i+1;j<p.n;++j){
                    if((p.flags(j)&2) || p.arr(j)+3600<now)continue;
                    unsigned k=dest[&p.stop(j)-tt.anchors];if(k==Count || (k==start && j!=i))continue;
                    reaches[k]=true;
                    if(end==Count || near(point(k),point(end))){last=j;if(end!=Count)break;}
                }
                if(last==board)continue;
                Departure row{};row.key=key;row.line=line;row.board=board;row.end=last;
                row.relation=relation;row.observed=now;row.call=i;
                row.dep=stamp;row.arr=p.arr(last);row.at=p.clock(stamp);row.to=dest[&p.stop(last)-tt.anchors];
                row.previous=dest[&p.stop(board)-tt.anchors];row.left=p.clock(startTime);
                // Fit the observation once. An elapsed interval implies at least that
                // much delay. Leave up to 30 s inside it for the unknown arrival or release.
                if(now>limit){
                    int64_t duration=here?ridebook::dwell(p,i):limit-startTime;
                    row.lag=int(now-limit)+int(std::min<int64_t>(30,duration/2));
                }
                if(here)row.score=now<=stamp?stamp-now:(now-stamp)/3+(now>row.arr?1800+now-row.arr:0);
                else row.score=now<=limit?std::abs(int(now-stamp)):7200+(now-limit);
                std::snprintf(row.train,sizeof(row.train),"%.31s",tt.label(key.run));offer(row);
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
    void scan(const uint8_t* pilot,size_t bytes,unsigned start,unsigned end,uint32_t now,Relation relation=Relation::Here){
        n=0;complete=false;std::memset(reaches,0,sizeof(reaches));
        if(!ready() || start>=Count || end>Count || now<14400)return;
        complete=true;
        for(int i=-1;i<int(lines.count()) && i<31;++i)if(Sections[start]&(1u<<(i+1))){
            FieldTrips::Table side;
            if(lines.inspect(i,side,pilot,bytes))table(i,side.tt,start,end,now,relation);else complete=false;
        }
    }
};
}
