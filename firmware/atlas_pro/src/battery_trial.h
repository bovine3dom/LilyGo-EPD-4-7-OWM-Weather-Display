// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <algorithm>
namespace badge::trial {
// Each minute starts the same journey at t=0. Only its output and the named loads change.
enum Load : uint8_t { Park, Receiver, Dim, Medium, Bright, Near2, Near10, Wide2, Wide10, DrawOnly, Pan, Clear, Wifi, Ble, Lora, SdIdle, SdRead, Cpu80, TouchOff, Filter, PanelOff, Near25, Wide25, PanWide, Schedule, Loads };
struct Setting { const char* name; unsigned hz,light; bool gps,submit; float metres; };
inline constexpr Setting Settings[]={
    {"Parked",0,0,false,false,4}, {"GPS + radio rail",0,0,true,false,4},
    {"Frontlight low",0,1,false,false,4},{"Frontlight medium",0,2,false,false,4},{"Frontlight high",0,3,false,false,4},
    {"Near / 2 Hz",2,0,false,true,4},{"Near / 10 Hz",10,0,false,true,4},
    {"Wide / 2 Hz",2,0,false,true,515},{"Wide / 10 Hz",10,0,false,true,515},
    {"Draw in RAM / 10 Hz",10,0,false,false,4},{"Pan / 10 s",10,0,false,true,4},
    {"Clear / 15 s",10,0,false,true,4},{"Wi-Fi listen",0,0,false,false,4},{"Bluetooth LE scan",0,0,false,false,4},
    {"LoRa RX + GPS rail",0,0,true,false,4},{"SD idle",0,0,true,false,4},{"SD reads",0,0,true,false,4},
    {"CPU at 80 MHz",0,0,false,false,4},{"Touch asleep",0,0,false,false,4},
    {"Rail filter replay",0,0,false,false,4},{"Panel supply off",0,0,false,false,4},
    {"Near / 25 Hz",25,0,false,true,4},{"Wide / 25 Hz",25,0,false,true,515},
    {"Wide pan / 10 s",10,0,false,true,515},{"Timetable search",0,0,false,false,4}
};
inline constexpr Load Plan[]={Park,Receiver,Lora,Receiver,Park,Wifi,Park,Ble,Park,Dim,Medium,Bright,Park,
                              Cpu80,TouchOff,SdIdle,SdRead,Park,Near2,Near10,Wide10,Wide2,DrawOnly,Pan,Clear,
                              Wide2,Wide10,Near10,Near2,Park,Filter,PanelOff,Park,Near25,Wide25,PanWide,Schedule,Park};
inline constexpr unsigned Steps=sizeof(Plan)/sizeof(*Plan);
static_assert(sizeof(Settings)/sizeof(*Settings)==Loads && Steps==38);
inline constexpr uint32_t Minute=60000, Warm=15000, MinMeasure=30000, SleepMs=90*Minute;
inline constexpr uint32_t RunTag=0x31544241,SleepTag=0x31544253; // version both the plan and the wire units
struct Count {uint32_t frames=0,paints=0,clears=0,bases=0,drawMs=0;};
struct Sample {uint32_t at=0;int mv=0,ma=0;Count work{};};
struct Row {
    uint64_t uwMs=0;uint32_t ms=0;Count work{};int32_t skipped=0;uint32_t reads=0,fixes=0;
    int mw()const{return ms?int((uwMs/ms+500)/1000):-1;}
};
struct Result {
    uint32_t tag=0,id=0;Row rows[Steps]{};
    bool valid()const{
        if(tag!=RunTag)return false;
        for(auto& r:rows)if(r.skipped?bool(r.ms || r.uwMs):(r.ms<MinMeasure || r.ms>Minute-Warm || r.uwMs>uint64_t(r.ms)*12000000))return false;
        return true;
    }
    int mean(Load load,unsigned limit=Steps)const{
        Row total;for(unsigned i=0;i<std::min(limit,Steps);++i)if(Plan[i]==load){total.ms+=rows[i].ms;total.uwMs+=rows[i].uwMs;}
        return total.mw();
    }
    bool skipped(Load load,unsigned limit)const{for(unsigned i=0;i<std::min(limit,Steps);++i)if(Plan[i]==load && rows[i].skipped)return true;return false;}
};
struct SleepResult {
    uint32_t tag=0,id=0,ms=0;int32_t before=0,after=0;
    bool valid()const{return tag==SleepTag && ms>=SleepMs && ms<SleepMs+60000 && after>=0 && before>=after && before<65535;}
    int tenthsMa()const{return valid() && before-after>=2?int((uint64_t(before-after)*36000000+ms/2)/ms):-1;}
};
struct Run {
    bool active=false,primed=false;unsigned step=0;
    uint32_t began=0,phaseAt=0;Sample prev{};Result result{};
    void start(uint32_t now,uint32_t id){*this={};active=true;began=phaseAt=now;result.id=id;}
    void enter(uint32_t now){phaseAt=now;primed=false;}
    bool due(uint32_t now)const{return active && now-phaseAt>=Minute;}
    void sample(Sample s){
        uint32_t age=s.at-phaseAt;
        if(!active || age<Warm || age>Minute || s.mv<2500 || s.mv>4500 || s.ma>0 || s.ma< -2500){primed=false;return;}
        uint32_t dt=s.at-prev.at;
        if(primed && dt && dt<=8000){
            auto& r=result.rows[step];
            // Exclude the whole interval if an unrelated maintenance clear occurred.
            r.work.clears+=s.work.clears-prev.work.clears;
            if(Plan[step]==Clear || s.work.clears==prev.work.clears){
                r.ms+=dt;r.uwMs+=uint64_t(-s.ma*s.mv-prev.ma*prev.mv)*dt/2;
                r.work.frames+=s.work.frames-prev.work.frames;r.work.paints+=s.work.paints-prev.work.paints;
                r.work.bases+=s.work.bases-prev.work.bases;r.work.drawMs+=s.work.drawMs-prev.work.drawMs;
            }
        }
        prev=s;primed=true;
    }
    enum Edge {Waiting,Next,Done,Short};
    Edge advance(uint32_t now){
        if(!active || (!due(now) && !result.rows[step].skipped))return Waiting;
        if(!result.rows[step].skipped && result.rows[step].ms<MinMeasure){active=false;return Short;}
        if(step+1==Steps){active=false;result.tag=RunTag;return Done;}
        ++step;enter(now);return Next;
    }
};
// Time slots, rather than a frame counter, select positions. A late paint skips to the right point.
inline unsigned poseSlot(uint32_t age){return age/100;}
inline unsigned paintSlot(unsigned tick,unsigned hz){return hz==2?tick/5*5:hz?tick:0;}
inline int panShift(Load load,unsigned tick){return (tick/100)%2?(load==Pan?120:load==PanWide?15450:0):0;}
}
