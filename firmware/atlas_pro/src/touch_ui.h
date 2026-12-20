// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "menu_nav.h"
#include <algorithm>
#include <cstdlib>
namespace badge {
struct HitRect {int x,y,w,h;bool hit(int a,int b)const{return a>=x && a<x+w && b>=y && b<y+h;}};
inline constexpr HitRect Less{316,32,58,60},More{450,32,58,60},Back{446,32,62,60},Keep{32,673,216,70},SaveButton{268,673,240,70};
inline HitRect menuRow(unsigned i){
    constexpr int y[]={145,201,257,313,404,460,516,572,664,744,824};
    static_assert(sizeof(y)/sizeof(*y)==unsigned(Choice::Dim));
    if(i<unsigned(Choice::Dim))return {30,y[i],480,i<unsigned(Choice::Evidence)?56:72};
    if(i>=unsigned(Choice::Phone) && i<unsigned(Choice::Count))return {30,152+int(i-unsigned(Choice::Phone))*104,480,88};
    return {};
}
inline constexpr HitRect DensityButton{32,852,476,70},PathList{32,314,476,164};
inline constexpr HitRect Locate{474,6,60,60},Spinner{6,36,20,20};
inline HitRect trainRow(unsigned i){return {30,180+int(i%5)*120,480,88};}
inline constexpr HitRect TestStop{374,864,134,64};
enum class Tap {None,Menu,Row,Dim,Bright,Train,Page,Keep,Save,Picker,Follow,PowerOff,TestAwake,TestSleep,TestStop,Find,Key,Result,Prev,Next,Any,Density,Paths,Relation,Delay,PhoneLeft,PhoneRight,PhoneAuto,PhoneFix,ResetOnly,Calls,CallPage,ReplayRide,Player,Seek,Connection,UsbRead,UsbWrite};
inline constexpr HitRect ConnectionButton{30,761,480,72};
inline HitRect playbackKey(unsigned i){
    if(i<5)return {30+97*int(i),330,92,76};
    return {30+244*int(i-5),491,236,76};
}
inline HitRect callButton(unsigned i){return {30+int(i)*165,868,150,72};}
inline constexpr HitRect AutoPhone{32,474,476,76},FixPhone{32,322,476,76};
inline constexpr HitRect Find{302,32,132,60},Prev{30,114,64,60},Next{446,114,64,60};
inline constexpr unsigned Results=7;
inline unsigned resultCount(View v){return v==View::Board?5:Results;}
inline HitRect relationRect(unsigned i){return {30+int(i)*162,178,156,56};}
inline HitRect delayRect(unsigned i){return {30+int(i)*97,240,92,56};}
inline bool searchView(View v){return v==View::Board || v==View::Alight || v==View::Departures || v==View::SetClock;}
inline HitRect resultRow(View v,unsigned i){return v==View::Departures?HitRect{30,185+int(i)*106,480,100}:HitRect{30,(v==View::Board?306:181)+int(i)*63,480,61};}
inline HitRect keyRect(View v,unsigned i){
    if(v==View::SetClock)return {30+int(i%3)*161,366+int(i/3)*139,156,132};
    if(i<10)return {12+int(i)*52,640,48,70};
    if(i<19)return {38+int(i-10)*52,715,48,70};
    if(i<26)return {90+int(i-19)*52,790,48,70};
    return i==26?HitRect{38,865,304,70}:HitRect{350,865,154,70};
}
struct Target {Tap tap=Tap::None;unsigned i=0;bool operator==(Target b)const{return tap==b.tap && i==b.i;}};
inline Target hit(View v,int x,int y,unsigned sheet,unsigned trainRows,bool twoRows=false){
    if(x<0 || x>=540 || y<0 || y>=952)return {};
    if(mapView(v))return {y>=(twoRows?896:920)?Tap::Picker:Tap::Menu};
    if(v==View::Sources)return {Tap::Menu};
    if(v==View::Menu){
        if(Less.hit(x,y))return {Tap::Dim};
        if(More.hit(x,y))return {Tap::Bright};
        for(unsigned i=0;i<unsigned(Choice::Dim);++i)if(menuRow(i).hit(x,y))return {Tap::Row,i};
        return {};
    }
    if(v==View::Settings)for(unsigned i=unsigned(Choice::Phone);i<unsigned(Choice::Count);++i)
        if(menuRow(i).hit(x,y))return {Tap::Row,i};
    if(v==View::BatteryTest){
        if(Keep.hit(x,y))return {Tap::TestAwake};
        if(SaveButton.hit(x,y))return {Tap::TestSleep};
    }
    if(Back.hit(x,y))return {Tap::Menu};
    if(v==View::History && trainRows && Find.hit(x,y))return {Tap::ReplayRide};
    if(v==View::Playback){
        for(unsigned i=0;i<3;++i)if(callButton(i).hit(x,y))return {Tap::Player,i};
        for(unsigned i=0;i<7;++i)if(playbackKey(i).hit(x,y))return {Tap::Seek,i};
        return {};
    }
    if(v==View::Trip && trainRows && Find.hit(x,y))return {Tap::Calls};
    if(v==View::Calls){
        for(unsigned i=0;i<3;++i)if((trainRows&(1u<<i)) && callButton(i).hit(x,y))return {Tap::CallPage,i};
        return {};
    }
    if(v==View::Phone){
        if(Keep.hit(x,y))return {Tap::PhoneLeft,trainRows};
        if(SaveButton.hit(x,y))return {Tap::PhoneRight,trainRows};
        if(AutoPhone.hit(x,y))return {Tap::PhoneAuto,trainRows};
        if(FixPhone.hit(x,y))return {Tap::PhoneFix,trainRows};
        return {};
    }
    if(v==View::Evidence){
        if(DensityButton.hit(x,y))return {Tap::Density};
        if(trainRows>4 && PathList.hit(x,y))return {Tap::Paths};
        return {};
    }
    if(v==View::Trains && Find.hit(x,y))return {Tap::Find};
    if(searchView(v)){
        if(v==View::Alight && Find.hit(x,y))return {Tap::Any};
        if(v==View::Board){
            for(unsigned i=0;i<3;++i)if(relationRect(i).hit(x,y))return {Tap::Relation,i};
            for(unsigned i=0;i<5;++i)if(delayRect(i).hit(x,y))return {Tap::Delay,i};
        }
        if(v!=View::SetClock){
            if(sheet && Prev.hit(x,y))return {Tap::Prev};
            if(sheet+resultCount(v)<trainRows && Next.hit(x,y))return {Tap::Next};
            for(unsigned i=0;i<resultCount(v) && sheet+i<trainRows;++i)if(resultRow(v,i).hit(x,y))return {Tap::Result,i};
        }
        if(v!=View::Departures)for(unsigned i=0;i<(v==View::SetClock?12u:28u);++i)
            if(keyRect(v,i).hit(x,y))return {Tap::Key,i};
        return {};
    }
    if(v==View::UsbDrive){
        if(Keep.hit(x,y))return {Tap::UsbRead};
        if(SaveButton.hit(x,y))return {Tap::UsbWrite};
        return {};
    }
    if(v==View::Power){if(Keep.hit(x,y))return {Tap::Keep};if(SaveButton.hit(x,y))return {Tap::PowerOff};return {};}
    if(v==View::Confirm){if(Keep.hit(x,y))return {Tap::ResetOnly};if(SaveButton.hit(x,y))return {Tap::Save};return {};}
    if(v==View::Trains && twoRows && ConnectionButton.hit(x,y))return {Tap::Connection};
    if(v==View::Trains && trainRows){
        unsigned first=(sheet%trainRows)/5*5;
        for(unsigned i=first;i<std::min(trainRows,first+5);++i)
            if(trainRow(i).hit(x,y))return {Tap::Train,i};
    }
    if(y>=846 && (v==View::Trains || v==View::Trip || v==View::History))return {Tap::Page};
    return {};
}
struct Point {int x,y;};
struct Contacts {Point p[2]{};uint8_t id[2]{};unsigned n=0;};
inline Point portraitPoint(unsigned x,unsigned y,unsigned w,unsigned h){
    if(w<2 || h<2 || x>=w || y>=h)return {-1,-1};
    if(w>h)return {539-int(y*539/(h-1)),int(x*959/(w-1))};
    return {int(x*539/(w-1)),int(y*959/(h-1))};
}
// GT911 status 0x814e: data ready, touch key, contact count. The round bezel key has no XY.
class TouchReport {
    bool keyHeld=false;
public:
    enum Event {None,Up,Down,Cancel,Home};
    Event decode(uint8_t status){
        if(!(status&0x80))return None;
        unsigned contacts=status&15;
        if(status&0x10){bool first=!keyHeld;keyHeld=true;return first && !contacts?Home:Cancel;}
        if(!contacts){keyHeld=false;return Up;}
        return !keyHeld && contacts<=2?Down:Cancel;
    }
};
class TapGesture {
    bool down=false,cancelled=false;Target first{};Point start{};
public:
    bool pressed()const{return down;}
    Target candidate()const{return down && !cancelled?first:Target{};}
    void cancel(){if(down)cancelled=true;}
    void contact(Point p,Target t,bool single){
        if(!down){down=true;cancelled=false;start=p;first=t;}
        if(!single || !(t==first) || std::abs(p.x-start.x)>22 || std::abs(p.y-start.y)>22)cancelled=true;
    }
    Target release(){auto result=down && !cancelled?first:Target{};down=cancelled=false;return result;}
};
struct LightLevel {
    static constexpr int Max=3;unsigned level=0;
    void restore(unsigned saved){level=saved<=Max?saved:0;}
    template<class SaveTo> bool step(int direction,SaveTo store){
        unsigned n=unsigned(std::clamp(int(level)+direction,0,Max));
        if(n==level || !store(n))return false;
        level=n;return true;
    }
    unsigned duty()const{constexpr unsigned pwm[]={0,50,100,230};return pwm[level];}
};
}
