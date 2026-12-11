// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "nmea.h"
#include <cstdio>
#include <ctime>
namespace badge {
// GPS1 holds observations, including missing seconds. Only the receiver input changes.
class GpsReplay {
    const uint8_t* samples=nullptr;uint32_t base=0,count=0,beginAt=0,next=0;bool running=false;
    template<class T> static T get(const uint8_t* p){T v;memcpy(&v,p,sizeof(v));return v;}
    static void coord(char (&out)[16],int32_t e7,bool lat){
        unsigned v=unsigned(std::abs(e7)),deg=v/10000000u,m=((v%10000000u)*60u+50u)/100u;
        if(m==6000000){++deg;m=0;}
        std::snprintf(out,sizeof(out),lat?"%02u%02u.%05u":"%03u%02u.%05u",deg,m/100000,m%100000);
    }
    static void sentence(Nmea& n,FixBatch& b,uint32_t now,const char* s){
        NavFix f;n.feed('$',now,f);uint8_t sum=0;for(;*s;++s){sum^=*s;n.feed(*s,now,f);}char end[6];std::snprintf(end,sizeof(end),"*%02X\n",sum);
        for(const char* c=end;*c;++c)if(n.feed(*c,now,f))b.push(f);
    }
public:
    bool open(const uint8_t* data,size_t len){running=false;samples=nullptr;if(!data || len<12 || memcmp(data,"GPS1",4))return false;
        base=get<uint32_t>(data+4);count=get<uint32_t>(data+8);if(base<946684800u || !count || count>86400 || len!=12+12*count)return false;
        for(unsigned i=0;i<count;++i){auto s=data+12+12*i;auto lat=get<int32_t>(s),lon=get<int32_t>(s+4);
            if(lat!=INT32_MIN && (lat< -900000000 || lat>900000000 || lon< -1800000000 || lon>1800000000 || get<uint16_t>(s+8)>14000 || get<uint16_t>(s+10)>=36000))return false;}
        samples=data+12;return true;
    }
    bool available()const{return samples!=nullptr;}bool active()const{return running;}
    void start(uint32_t now){beginAt=now;next=0;running=available();}void stop(){running=false;}
    uint32_t utc(uint32_t now)const{return base+(now-beginAt)/1000;}
    bool ended(uint32_t now)const{return running && (now-beginAt)/1000>=count;}
    void poll(uint32_t now,Nmea& parser,FixBatch& batch){
        if(!running)return;
        uint32_t current=std::min(count-1,(now-beginAt)/1000);if(current>next+8)next=current; // wake: fresh evidence only
        for(;next<=current;++next){auto s=samples+next*12;auto lat=get<int32_t>(s),lon=get<int32_t>(s+4);time_t t=base+next;tm date{};gmtime_r(&t,&date);
            char tod[12],day[12],a[16],b[16],line[128];strftime(tod,sizeof(tod),"%H%M%S",&date);strftime(day,sizeof(day),"%d%m%y",&date);
            uint32_t at=beginAt+next*1000;
            if(lat==INT32_MIN){std::snprintf(line,sizeof(line),"GNRMC,%s,V,,,,,,,%s,,,N",tod,day);sentence(parser,batch,at,line);continue;}
            coord(a,lat,true);coord(b,lon,false);char ns=lat<0?'S':'N',ew=lon<0?'W':'E';
            std::snprintf(line,sizeof(line),"GNGGA,%s,%s,%c,%s,%c,1,09,1.3,0,M,0,M,,",tod,a,ns,b,ew);sentence(parser,batch,at,line);
            std::snprintf(line,sizeof(line),"GNRMC,%s,A,%s,%c,%s,%c,%.3f,%.2f,%s,,,A",tod,a,ns,b,ew,get<uint16_t>(s+8)/51.44444,get<uint16_t>(s+10)*.01,day);sentence(parser,batch,at,line);
        }
    }
};
}
