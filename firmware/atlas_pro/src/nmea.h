// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gnss_sky.h"
#include "../../../tools/field_atlas/motion_quality.hpp"
#include "altimeter.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
namespace badge {
struct NavFix {double lat=0,lon=0;float speed=0,course=0,sigma=8;uint32_t utc=0,unixSeconds=0;bool hasSpeed=false,hasCourse=false,hasPrecision=false;field::MotionQuality uncertainty{};};
// A position-only report can precede the measured speed for the same second.
struct SpeedReading {
    float speed=-1;uint32_t at=0;
    void observe(const NavFix& f,uint32_t now){if(f.hasSpeed){speed=f.speed<.5f?0:f.speed;at=now;}}
    int kmh(uint32_t now)const{return speed>=0 && now-at<=3000?int(lroundf(speed*3.6f)):-1;}
};
// Keep real receiver intervals when a panel clear leaves several NMEA epochs in the UART.
struct EpochTicks {
    bool seen=false;uint32_t previous=0,tick=0,receipt=0;
    uint32_t at(uint32_t tod,uint32_t rx){
        uint32_t step=(86400000u+tod-previous)%86400000u,next=rx,expected=tick+step;
        if(seen && rx-receipt<=15000 && step<=15000){
            int32_t lag=int32_t(rx-expected);
            if(lag>=0 && lag<=1500)next=expected;
        }
        seen=true;previous=tod;receipt=rx;return tick=next;
    }
};
class FixBatch {
    static constexpr unsigned Cap=16;NavFix ring[Cap];unsigned head=0,n=0;
public:
    void push(const NavFix& f){
        unsigned end=(head+n)%Cap,last=(end+Cap-1)%Cap;
        if(n && ring[last].utc==f.utc){
            if(f.hasSpeed || (!ring[last].hasSpeed && f.unixSeconds))ring[last]=f;
            else if(f.unixSeconds)ring[last].unixSeconds=f.unixSeconds;
            return;
        }
        ring[end]=f;if(n==Cap)head=(head+1)%Cap;else ++n;
    }
    template<class F> void deliver(uint32_t now,EpochTicks& ticks,F accept){
        if(!n)return;
        uint32_t newest=ring[(head+n-1)%Cap].utc;
        for(unsigned i=0;i<n;++i){auto& f=ring[(head+i)%Cap];
            auto lag=(86400000u+newest-f.utc)%86400000u;
            if(lag<=15000)accept(f,ticks.at(f.utc,now-lag));
        }
        n=head=0;
    }
};
inline bool number(const char* s,double& v){char* end;v=strtod(s,&end);return end!=s && *end==0 && std::isfinite(v);}
inline bool coordinate(const char* text,const char* hemi,bool latitude,double& out){
    double n;if(!number(text,n) || n<0 || n>(latitude?9000:18000) || strlen(hemi)!=1)return false;
    int deg=int(n/100);double m=n-100*deg;out=deg+m/60;
    if(m>=60 || out>(latitude?90:180))return false;
    if(*hemi==(latitude?'S':'W'))out=-out;else if(*hemi!=(latitude?'N':'E'))return false;
    return true;
}
inline bool epoch(const char* s,uint32_t& ms){
    if(strlen(s)<6)return false;
    for(int i=0;i<6;++i)if(s[i]<'0' || s[i]>'9')return false;
    if(s[6]){if(s[6]!='.' || !s[7])return false;for(auto p=s+7;*p;++p)if(*p<'0' || *p>'9')return false;}
    double v;if(!number(s,v) || v<0 || v>=240000)return false;
    int t=int(v),h=t/10000,m=t/100%100;double sec=v-h*10000-m*100;
    if(h>=24 || m>=60 || sec>=60)return false;
    ms=std::min(86399999u,uint32_t(lround(1000*(h*3600+m*60+sec))));return true;
}
// UTC from a checked RMC ddmmyy field. GGA alone supplies no date.
inline uint32_t dated(const char* s,uint32_t ms){
    if(std::strlen(s)!=6 || ms>=86400000)return 0;
    for(int i=0;i<6;++i)if(s[i]<'0' || s[i]>'9')return 0;
    auto pair=[&](int i){return (s[i]-'0')*10+s[i+1]-'0';};
    int d=pair(0),m=pair(2),y=pair(4);y+=y>=80?1900:2000;
    static constexpr int lengths[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if(m<1 || m>12 || d<1 || d>lengths[m-1]+int(m==2 && y%4==0))return 0;
    uint32_t days=365*(y-1970)+(y-1969)/4;
    for(int i=1;i<m;++i)days+=lengths[i-1]+int(i==2 && y%4==0);
    return (days+d-1)*86400u+ms/1000;
}
class Nmea {
    char buf[192]={};unsigned len=0;NavFix pending{},previous{};bool queued=false,havePrev=false;
    uint32_t due=0,prevAt=0,lastGga=0,viewSince=0;
    bool publish(NavFix f,uint32_t now,bool motion,NavFix& out){
        // A UART drain can contain several seconds, or split one second across drains.
        // Derive motion over receiver time. Keep hasSpeed exclusive to measured speed.
        uint32_t step=(86400000u+f.utc-previous.utc)%86400000u;
        bool recent=havePrev && now-prevAt<60000;
        if(recent && (step>43200000u || (!step && !(f.hasSpeed && !previous.hasSpeed) && !(f.unixSeconds && !previous.unixSeconds))))return false;
        if(!motion && recent && !step){
            if(!f.hasSpeed)f.speed=previous.speed;
            if(!f.hasCourse && previous.hasCourse){f.course=previous.course;f.hasCourse=true;}
        }
        if(!motion && recent && step>=250 && step<6000){
            float dx=(f.lon-previous.lon)*111320*cos(f.lat*.01745329252),dy=(f.lat-previous.lat)*111130;
            float m=hypotf(dx,dy),v=m*1000/step;
            if(m>std::max(3.f,f.sigma*.8f) && v<120){
                if(!f.hasSpeed)f.speed=v;
                if(!f.hasCourse){f.course=atan2f(dx,dy)*57.29578f;f.hasCourse=true;}
            }
        }
        previous=out=f;havePrev=true;prevAt=now;++fixes;return true;
    }
public:
    void restartSentence(){len=0;}
    uint32_t ggaAt()const{return lastGga;}
    Altimeter height;
    bool measuredGga=false;
    uint32_t bytes=0,good=0,bad=0,rmc=0,gga=0,fixes=0,lastGood=0;
    int used=-1,view=-1,quality=0;float hdop=0;uint32_t ggaUtcMs=UINT32_MAX;
    // EpochTicks removes serial and panel delay for the motion model.
    // Sky observations carry UART receipt time. Join only the matching epoch.
    uint32_t radioAt(uint32_t tick,uint32_t tod)const{
        return havePrev && previous.utc==tod && prevAt-tick<=1500?prevAt:tick;
    }
    bool pull(uint32_t now,NavFix& out){if(!queued || int32_t(now-due)<0)return false;queued=false;return publish(pending,now,false,out);}
    bool feed(char c,uint32_t now,NavFix& out,GnssSky* sky=nullptr){
        ++bytes;if(c=='$'){len=0;buf[len++]=c;return false;}if(!len || c=='\r')return false;
        if(c!='\n'){if(len<sizeof(buf)-1)buf[len++]=c;else{len=0;++bad;}return false;}
        buf[len]=0;len=0;char* star=strchr(buf,'*');if(!star || strlen(star+1)!=2){++bad;return false;}
        unsigned sum=0;for(char* p=buf+1;p<star;++p)sum^=uint8_t(*p);
        char* end;long check=strtol(star+1,&end,16);if(*end || long(sum)!=check){++bad;return false;}
        *star=0;++good;lastGood=now;
        char* f[23];unsigned n=0;char* p=buf;while(p && n<23){f[n++]=p;p=strchr(p,',');if(p)*p++=0;}
        if(strlen(f[0])!=6)return false;
        if(sky)sky->note(f,n,now);
        const char* type=f[0]+3;
        if(!strcmp(type,"GSV") && n>=4){double v;if(number(f[3],v) && v>=0 && v<100){
            if(now-viewSince>7000 || view<0){view=int(v);viewSince=now;}else view=std::max(view,int(v));}return false;}
        if(!strcmp(type,"GSA") && n>=3){double dim,v;
            height.geometry(number(f[2],dim) && dim==3?3:0,n>=18 && number(f[17],v)?float(v):0,now);return false;}
        NavFix f0;
        if(!strcmp(type,"GGA") && n>=9){
            ++gga;measuredGga=false;double q,s,h;quality=number(f[6],q) && q>=0 && q<=9?int(q):0;
            used=number(f[7],s) && s>=0 && s<100?int(s):-1;
            hdop=number(f[8],h) && h>0 && h<100?float(h):0;lastGga=now;
            bool timed=epoch(f[1],f0.utc);ggaUtcMs=timed?f0.utc:UINT32_MAX;
            if(quality<1 || quality>5 || !timed || !coordinate(f[2],f[3],true,f0.lat) || !coordinate(f[4],f[5],false,f0.lon))return false;
            measuredGga=true;
            double hmsl;if(n>=11 && used>=4 && hdop>0 && hdop<=5 && !strcmp(f[10],"M") && number(f[9],hmsl))
                height.sample(float(hmsl),f0.utc,now);
            if(havePrev && previous.utc==f0.utc)return false;
            bool release=queued && pending.utc!=f0.utc && publish(pending,now,false,out);
            f0.hasPrecision=hdop>0;f0.sigma=hdop?std::max(4*hdop,3.f):8;pending=f0;due=now+320;queued=true;return release;
        }
        if(strcmp(type,"RMC") || n<10)return false;
        ++rmc;
        if(strcmp(f[2],"A") || (n>12 && *f[12] && strchr("NEMS",*f[12])) || !epoch(f[1],f0.utc) ||
           !coordinate(f[3],f[4],true,f0.lat) || !coordinate(f[5],f[6],false,f0.lon))return false;
        double k=0,d=0;if((*f[7] && !number(f[7],k)) || (*f[8] && !number(f[8],d)) || k<0 || k>500 || d<0 || d>360)return false;
        if(queued && pending.utc==f0.utc)queued=false;
        f0.unixSeconds=dated(f[9],f0.utc);f0.hasSpeed=*f[7];f0.hasCourse=*f[8];
        f0.speed=k*.5144444;f0.course=d;f0.hasPrecision=quality>=1 && quality<=5 && hdop>0 && now-lastGga<2500;
        f0.sigma=f0.hasPrecision?std::max(4*hdop,3.f):8;
        return publish(f0,now,*f[7] && (*f[8] || k<1),out);
    }
};
}
