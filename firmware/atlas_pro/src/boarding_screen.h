// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "boarding.h"
#include "trip_screens.h"
#include "world_zones.h"

namespace badge::boarding {
struct Screen {
    Directory dir;
    unsigned start=Count,end=Count,found=0;uint16_t hits[Count]{};
    char text[24]{};bool error=false;
    static constexpr const char* Letters="qwertyuiopasdfghjklzxcvbnm ";
    static constexpr const char* Digits="123456789<0+";
    Screen(const FieldTrips& f,const ridebook::StationPlaces& p):dir(f,p){}
    unsigned count(View v)const{return v==View::Departures?dir.n:v==View::SetClock?0:found;}
    void filter(View v){found=dir.search(text,v==View::Alight,hits);}
    void open(View v){
        text[0]=0;error=false;
        if(v==View::Board)start=Count;
        if(v==View::Alight || v==View::Board){end=Count;filter(v);}
        if(v==View::SetClock){
            // Prefill only the build date. The user must confirm the local date and supply the time.
            const char* date=__DATE__;unsigned month=1;
            while(month<12 && std::strncmp(date,"JanFebMarAprMayJunJulAugSepOctNovDec"+3*(month-1),3))++month;
            std::snprintf(text,sizeof(text),"%c%c%02u%.4s",date[4]==' '?'0':date[4],date[5],month,date+7);
        }
    }
    void key(View v,unsigned index){
        bool clock=v==View::SetClock;size_t n=std::strlen(text);error=false;
        if(index==(clock?9u:27u)){if(n)text[n-1]=0;}
        else if(n<(clock?12:sizeof(text)-1) && index<(clock?11u:27u)){
            text[n]=clock?Digits[index]:Letters[index];text[n+1]=0;}
        if(!clock)filter(v);
    }
    int zoneId(const WorldZones& zones)const{
        auto a=dir.point(start);return zones.locate(47.1+a.north/111132.,9.+a.east/(111320.*.68072087));
    }
    uint32_t clockUTC(const WorldZones& zones)const{
        if(std::strlen(text)!=12 || start>=Count)return 0;
        auto pair=[&](unsigned i){return (text[i]-'0')*10+text[i+1]-'0';};
        int y=100*pair(4)+pair(6),m=pair(2),d=pair(0),h=pair(8),minute=pair(10);
        if(y<2020 || y>2037 || m<1 || m>12 || d<1 || d>31 || h>=24 || minute>=60)return 0;
        int days=ridebook::ordinal(y,m,d);if(ridebook::civil(days).d!=d)return 0;
        int id=zoneId(zones);int64_t wall=int64_t(days)*86400+h*3600+minute*60;
        int offset=zones.offset(id,wall);if(offset==WorldZones::Unknown)return 0;
        int64_t utc=wall-60*offset;
        return zones.offset(id,utc)==offset?uint32_t(utc):0;
    }
    template<class Ink> void paint(Ink& c,View view,unsigned first)const{
        bool clock=view==View::SetClock,runs=view==View::Departures,to=view==View::Alight;
        header(c,clock?"Set local time":runs?"Departures":to?"Get off at":"Board at");
        auto button=[&](HitRect r,const char* s,int h){outline(c,r);c.text(r.x+(r.w-int(std::strlen(s))*h/2)/2,r.y+(r.h-h)/2,h,s,r.x+r.w-6);};
        if(clock){
            c.text(32,140,24,dir.name(start));c.text(32,204,16,"DAY / MONTH / YEAR        TIME NOW");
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
        if(first+Results<total)button(Next,">",32);
        char label[64];
        if(runs)std::snprintf(label,sizeof(label),"%.31s",dir.name(start));
        else std::snprintf(label,sizeof(label),"%s_",text);
        c.text(108,132,std::strlen(label)>26?16:24,label,434);
        if(!total)c.text(32,215,24,!dir.ready()?"Station data unavailable":runs || (to && !*text)?"No departures in this time window.":"No matching stations");
        for(unsigned j=0;j<Results && first+j<total;++j){auto r=resultRow(view,j);unsigned i=first+j;
            c.box(r.x,r.y,r.w,1);
            if(!runs){c.text(44,r.y+18,24,dir.name(hits[i]));continue;}
            auto& row=dir.rows[i];char dep[12],arr[12];scheduleClock(dep,row.at);scheduleClock(arr,row.at+row.arr-row.dep);
            std::snprintf(label,sizeof(label),"%s  %.31s",dep,row.train);
            c.text(44,r.y+14,24,label);
            std::snprintf(label,sizeof(label),"%s  %.31s",arr,dir.name(row.to));
            c.text(44,r.y+51,24,label);
        }
        if(runs){if(!dir.complete)c.text(32,926,16,"Some timetables are unavailable.");return;}
        for(unsigned i=0;i<28;++i){char s[]={i<26?char(Letters[i]-32):' ',0};button(keyRect(view,i),i==27?"<":i==26?"Space":s,i==26?24:32);}
    }
};
}
