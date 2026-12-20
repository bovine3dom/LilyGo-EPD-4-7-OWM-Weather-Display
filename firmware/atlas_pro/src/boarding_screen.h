// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef H752_EUROPE
#include "card_boarding.h"
#else
#include "boarding.h"
#endif
#include <utility>
#include "trip_screens.h"
#include "world_zones.h"

namespace badge::boarding {
using Relation=ridebook::Relation;
template<class Index,unsigned Count,unsigned Capacity=Count> struct StationScreen {
    Index dir;
    unsigned start=Count,end=Count,found=0;uint16_t hits[Capacity]{};
    char text[24]{};bool error=false,pending=false;
    bool standalone=false,prefilled=false;
    int clockZone=-1;const char* zoneLabel="UTC";
    Relation relation=Relation::Here;unsigned delay=0;
    void chooseDelay(unsigned i){if(i<ridebook::DelayBand::Count)delay=i;}
    uint32_t observed=0;
    static constexpr const char* Letters="qwertyuiopasdfghjklzxcvbnm ";
    static constexpr const char* Digits="123456789<0+";
    template<class... Args> explicit StationScreen(Args&&... args):dir(std::forward<Args>(args)...){}
    unsigned count(View v)const{return v==View::Departures?dir.n:v==View::SetClock?0:found;}
    void filter(View v){found=dir.search(text,v==View::Alight,hits);}
    void beginDestinations(){
        text[0]=0;error=false;end=Count;found=0;pending=true;
    }
    void finishDestinations(){pending=false;filter(View::Alight);}
    void open(View v){
        text[0]=0;error=pending=standalone=prefilled=false;
        if(v==View::Board){start=Count;observed=0;}
        if(v==View::Alight || v==View::Board){end=Count;filter(v);}
        if(v==View::SetClock){
            // Prefill only the build date. The user must confirm the local date and supply the time.
            const char* date=__DATE__;unsigned month=1;
            while(month<12 && std::strncmp(date,"JanFebMarAprMayJunJulAugSepOctNovDec"+3*(month-1),3))++month;
            std::snprintf(text,sizeof(text),"%c%c%02u%.4s",date[4]==' '?'0':date[4],date[5],month,date+7);
        }
    }
    void settingsClock(const WorldZones& zones,int id,int64_t utc){
        open(View::SetClock);standalone=true;
        clockZone=zones.offset(id,utc)==WorldZones::Unknown?-1:id;
        zoneLabel=clockZone<0?"UTC":zones.name(id);
        if(utc<1577836800 || utc>INT32_MAX)return;
        prefilled=true;
        auto t=utc+60*(clockZone<0?0:zones.offset(id,utc));auto date=ridebook::civil(t/86400);
        std::snprintf(text,sizeof(text),"%02u%02u%04u%02u%02u",unsigned(date.d)%32,unsigned(date.m)%13,
            unsigned(date.y)%10000,unsigned(t/3600%24),unsigned(t/60%60));
    }
    void edit(View v,const uint8_t* keys,unsigned count){
        bool clock=v==View::SetClock;size_t n=std::strlen(text);error=false;
        if(prefilled && count){
            if(keys[0]!=9)n=8; // Start a replacement time. Backspace still edits one digit.
            prefilled=false;
        }
        for(unsigned j=0;j<count;++j){
            unsigned index=keys[j];
            if(index==(clock?9u:27u)){if(n)--n;}
            else if(n<(clock?12:sizeof(text)-1) && index<(clock?11u:27u))
                text[n++]=clock?Digits[index]:Letters[index];
        }
        text[n]=0;
        if(!clock && !pending)filter(v);
    }
    void key(View v,uint8_t index){edit(v,&index,1);}
    int zoneId(const WorldZones& zones)const{
        return dir.zoneId(start,zones);
    }
    uint32_t clockUTC(const WorldZones& zones)const{
        if(std::strlen(text)!=12 || (!standalone && start>=Count))return 0;
        auto pair=[&](unsigned i){return (text[i]-'0')*10+text[i+1]-'0';};
        int y=100*pair(4)+pair(6),m=pair(2),d=pair(0),h=pair(8),minute=pair(10);
        if(y<2020 || y>2037 || m<1 || m>12 || d<1 || d>31 || h>=24 || minute>=60)return 0;
        int days=ridebook::ordinal(y,m,d);if(ridebook::civil(days).d!=d)return 0;
        int id=standalone?clockZone:zoneId(zones);int64_t wall=int64_t(days)*86400+h*3600+minute*60;
        if(standalone && id<0)return uint32_t(wall);
        int offset=zones.offset(id,wall);if(offset==WorldZones::Unknown)return 0;
        int64_t utc=wall-60*offset;
        return zones.offset(id,utc)==offset?uint32_t(utc):0;
    }
    template<class Ink> void paint(Ink& c,View view,unsigned first)const{
        bool clock=view==View::SetClock,runs=view==View::Departures,to=view==View::Alight;
        header(c,clock?(standalone?"Date & time":"Set local time"):runs?(relation==Relation::Next?"Arrivals":"Departures"):to?"Get off at":"Which station?");
        if(view==View::Board)for(unsigned j=0;j<3;++j){
            auto r=relationRect(j);outline(c,r,unsigned(relation)==j?5:1);
            // Direction of travel runs from left to right. The dot is the named station.
            int y=r.y+r.h/2,x=r.x+(j==0?17:j==1?29:41);
            for(int d=-5;d<=5;++d){int half=std::abs(d)==5?2:std::abs(d)==4?4:5;
                c.box(x-half,y+d,2*half+1,1);}
            if(j==1)outline(c,{x-11,y-11,23,23});
            else{
                int tip=r.x+(j?32:44);c.box(tip-19,y-1,20,3);
                for(int d=0;d<8;++d){c.box(tip-d,y-d,2,2);c.box(tip-d,y+d,2,2);}
            }
            c.text(r.x+51,y-12,24,j==0?"Previous":j==1?"Here":"Next");
        }
        auto button=[&](HitRect r,const char* s,int h){outline(c,r);c.text(r.x+(r.w-int(std::strlen(s))*h/2)/2,r.y+(r.h-h)/2,h,s,r.x+r.w-6);};
        if(view==View::Board){
            constexpr const char* labels[]={"0m","+5m","+15m","+30m","+1h"};
            static_assert(sizeof(labels)/sizeof(*labels)==ridebook::DelayBand::Count);
            for(unsigned j=0;j<ridebook::DelayBand::Count;++j){
                auto r=delayRect(j);outline(c,r,delay==j?5:1);
                c.text(r.x+(r.w-int(std::strlen(labels[j]))*12)/2,r.y+16,24,labels[j]);
            }
        }
        if(clock){
            c.text(32,140,24,standalone?zoneLabel:dir.name(start));c.text(32,204,16,"DAY / MONTH / YEAR        TIME NOW");
            char mask[]="__/__/____  __:__";unsigned k=0;
            for(char& ch:mask)if(ch=='_' && text[k])ch=text[k++];
            c.text(32,243,32,mask);
            if(error)c.text(32,304,24,"Check the date and local time.");
            for(unsigned i=0;i<12;++i){char s[]={Digits[i],0};button(keyRect(view,i),i==11?"OK":s,32);}
            return;
        }
        if(to)button(Find,"Any stop",24);
        unsigned total=count(view);
        if(first)button(Prev,"<",32);
        if(first+resultCount(view)<total)button(Next,">",32);
        char label[64];
        if(runs)std::snprintf(label,sizeof(label),"%.31s",dir.name(start));
        else std::snprintf(label,sizeof(label),"%s_",text);
        c.text(108,132,std::strlen(label)>26?16:24,label,434);
        if(!total && !pending)c.text(32,view==View::Board?326:215,24,!dir.ready()?"Station data unavailable":runs || (to && !*text)?"No departures in this time window.":"No matching stations");
        for(unsigned j=0;j<resultCount(view) && first+j<total;++j){auto r=resultRow(view,j);unsigned i=first+j;
            c.box(r.x,r.y,r.w,1);
            if(!runs){
                auto name=dir.name(hits[i]);int h=std::strlen(name)>38?16:24;
                c.text(44,r.y+30-h/2,h,name);continue;
            }
            auto& row=dir.rows[i];char dep[12],arr[12];scheduleClock(dep,row.departureClock);scheduleClock(arr,dir.arrival(row));
            std::snprintf(label,sizeof(label),"%s  %.31s",dep,row.train);
            c.text(44,r.y+14,24,label);
            if(relation==Relation::Next && row.arr==row.dep && row.previous<Count){
                scheduleClock(dep,row.left);std::snprintf(label,sizeof(label),"From %s  %.26s",dep,dir.name(row.previous));
            }else std::snprintf(label,sizeof(label),"%s  %.31s",arr,dir.name(row.to));
            c.text(44,r.y+51,24,label);
        }
        if(runs){if(!dir.complete)c.text(32,926,16,"Some timetables are unavailable.");return;}
        for(unsigned i=0;i<28;++i){char s[]={i<26?char(Letters[i]-32):' ',0};button(keyRect(view,i),i==27?"<":i==26?"Space":s,i==26?24:32);}
    }
};
#ifdef H752_EUROPE
constexpr unsigned Count=card::StationKeys::None;
using Screen=StationScreen<card::BoardDirectory,Count,512>;
#else
using Screen=StationScreen<Directory,Count>;
#endif
}
