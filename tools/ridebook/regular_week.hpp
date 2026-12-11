// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
namespace ridebook {
// Integer civil-day conversions (Gregorian calendar, Unix epoch). Weekday zero is Monday.
inline int ordinal(int y,int m,int d){
    y-=m<=2;int era=y/400,yo=y-era*400,mp=m+(m>2?-3:9);
    return era*146097+yo*365+yo/4-yo/100+(153*mp+2)/5+d-1-719468;
}
struct Civil {int y,m,d;uint32_t key()const{return y*10000u+m*100u+d;}};
inline Civil civil(int days){
    int a=days+719468,era=a/146097,doe=a-era*146097,yo=(doe-doe/1460+doe/36524-doe/146096)/365;
    int doy=doe-(365*yo+yo/4-yo/100),mp=(5*doy+2)/153,m=mp+(mp<10?3:-9);
    return {yo+era*400+(m<=2),m,doy-(153*mp+2)/5+1};
}
inline int weekday(int days){return (days+3)%7;}
struct LaterDay {uint32_t key=0;int64_t start=0;unsigned month=0,weekday=0;};
inline LaterDay swissLaterDay(int day){
    auto d=civil(day);if(d.y<1996 || d.y>2106)return {};
    int mar=ordinal(d.y,3,31),oct=ordinal(d.y,10,31);
    // Forecast rule in the supplied edition: summer begins/ends on the last Sunday.
    // GTFS service zero is local noon minus twelve elapsed hours, including on a clock-change day.
    mar-=(weekday(mar)+1)%7;oct-=(weekday(oct)+1)%7;
    return {d.key(),int64_t(day)*86400-(day>=mar && day<oct?7200:3600),unsigned(d.m-1),unsigned(weekday(day))};
}
inline LaterDay swissLaterKey(uint32_t key){
    int y=key/10000,m=key/100%100,d=key%100;
    if(y<1996 || y>2106 || m<1 || m>12 || d<1 || d>31)return {};
    auto out=swissLaterDay(ordinal(y,m,d));return out.key==key?out:LaterDay{};
}
}
