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
inline bool matches(const char* name,const char* query){
    if(!*query)return true;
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
        folded[out]=0;if(std::strstr(folded,query))return true;
    }
    return false;
}
struct Choice {
    ridebook::RunKey key{};int line=-2;unsigned board=0,end=0;
};
// A rider choice gives a schedule prior. Never call RideSession::fix or open a measured stop here.
inline ridebook::Forecast projected(const ridebook::RunPlan& p,const Choice& c,int64_t unixMs){
    ridebook::Forecast m;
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
    void offer(Departure row,uint32_t now){
        // A departure is useful for the whole ride. Keep imminent trains and late arrivals within reach.
        auto score=[&](const Departure& d){
            if(now<=d.dep)return d.dep-now;
            return (now-d.dep)/3+(now>d.arr?1800+now-d.arr:0);
        };
        unsigned i=0;
        for(;i<n;++i){auto& old=rows[i];
            if(old.dep==row.dep && old.arr==row.arr && old.to==row.to && !strcmp(row.train,old.train))return;
            if(score(row)<score(old) || (score(row)==score(old) && row.dep<old.dep))break;}
        if(i==Limit)return;
        if(n<Limit)++n;
        for(unsigned j=n-1;j>i;--j)rows[j]=rows[j-1];
        rows[i]=row;
    }
    void table(int line,const ridebook::Timetable& tt,unsigned start,unsigned end,uint32_t now){
        unsigned dest[ridebook::Timetable::MaxStations];bool src[ridebook::Timetable::MaxStations];
        for(unsigned i=0;i<tt.stations;++i){auto a=tt.anchors[i];a.id=sites.canonical(a.id);
            src[i]=near(a,point(start));dest[i]=Count;
            for(unsigned k=0;k<Count;++k)if((Sections[k]&(1u<<(line+1))) && point(k).id==a.id){dest[i]=k;break;}}
        const uint32_t from=now-4*3600,until=now+2*3600;
        tt.visitRuns(from,until,[&](ridebook::RunKey key,const ridebook::RunPlan& p){
            for(unsigned i=0;i+1<p.n;++i){
                if(!src[&p.stop(i)-tt.anchors] || (p.flags(i)&2) || p.dep(i)<from || p.dep(i)>until)continue;
                unsigned last=i;
                for(unsigned j=i+1;j<p.n;++j){
                    if((p.flags(j)&2) || p.arr(j)+3600<now)continue;
                    unsigned k=dest[&p.stop(j)-tt.anchors];if(k==Count || k==start)continue;
                    reaches[k]=true;
                    if(end==Count || near(point(k),point(end))){last=j;if(end!=Count)break;}
                }
                if(last==i)continue;
                Departure row{};row.key=key;row.line=line;row.board=i;row.end=last;
                row.dep=p.dep(i);row.arr=p.arr(last);row.at=p.clock(row.dep);row.to=dest[&p.stop(last)-tt.anchors];
                std::snprintf(row.train,sizeof(row.train),"%.31s",tt.label(key.run));offer(row,now);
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
        unsigned found=0;
        for(unsigned k=0;k<Count;++k)if((!onward || reaches[k]) && matches(name(k),text))out[found++]=k;
        return found;
    }
    void scan(const uint8_t* pilot,size_t bytes,unsigned start,unsigned end,uint32_t now){
        n=0;complete=false;std::memset(reaches,0,sizeof(reaches));
        if(!ready() || start>=Count || end>Count || now<14400)return;
        complete=true;
        for(int i=-1;i<int(lines.count()) && i<31;++i)if(Sections[start]&(1u<<(i+1))){
            FieldTrips::Table side;
            if(lines.inspect(i,side,pilot,bytes))table(i,side.tt,start,end,now);else complete=false;
        }
    }
};
}
