// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>

namespace badge::phone {
// A SYNC with profile 20 carries a complete gauge boundary in one default ATT read.
struct NightMark {
    uint32_t run=0;
    uint16_t remaining=0,seconds=0;
    uint8_t index=0,polls=0,replies=0,withMotion=0;
    unsigned append(uint8_t* out)const{
        auto word=[out](unsigned i,uint16_t v){out[i]=v;out[i+1]=v>>8;};
        out[3]=20;out[8]=index;
        word(9,run);word(11,run>>16);word(13,remaining);word(15,seconds);
        out[17]=polls;out[18]=replies;out[19]=withMotion;
        return 20;
    }
};

// Keep the gauge change independent of the sampled current: short radio bursts
// can fall between gauge polls. Each sealed row also survives a missed BLE read.
struct NightResult {
    static constexpr unsigned Steps=6;
    static constexpr uint32_t Tag=0x31525750;
    struct Row {
        uint64_t twiceMaMs=0;
        uint32_t span=0,sampled=0,radioMs=0,blocks=0;
        uint16_t last=0;
        uint8_t polls=0,replies=0,withMotion=0;
    } rows[Steps]{};
    uint32_t tag=Tag,id=0;
    uint16_t first=0;
    uint8_t count=0;
    bool valid()const{return tag==Tag && first && first<=30000 && count<=Steps;}
    NightMark mark()const{
        NightMark m;m.run=id;m.index=count;m.remaining=first;
        if(count){
            const auto& r=rows[count-1];
            m.remaining=r.last;
            m.seconds=r.span/1000;m.polls=r.polls;m.replies=r.replies;m.withMotion=r.withMotion;
        }
        return m;
    }
};

struct NightRun {
    static constexpr uint32_t Settle=300000,Phase=2400000;
    static constexpr uint32_t intervals[]={0,120000,60000,60000,120000,0};
    static_assert(sizeof(intervals)/sizeof(intervals[0])==NightResult::Steps);
    NightResult result{};
    bool active=false,pending=false;
    unsigned misses=0;
    uint32_t at=0,again=0,prev=0;
    int prevMa=0;
    bool sampled=false;
    void start(uint32_t now,uint32_t id){*this={};active=true;at=now;result.id=id;}
    bool measuring()const{return active && result.first && result.count<NightResult::Steps;}
    void sample(uint32_t now,int ma){
        if(!measuring() || ma>0 || ma< -3000){sampled=false;return;}
        uint32_t dt=now-prev;
        if(sampled && dt<=11000){
            auto& row=result.rows[result.count];
            row.twiceMaMs+=uint64_t(-ma-prevMa)*dt;row.sampled+=dt;
        }
        sampled=true;prevMa=ma;prev=now;
    }
    enum Action {Wait,Seal,Send,Poll,Finish,Abort};
    Action due(uint32_t now)const{
        if(!active)return Wait;
        if(misses>=3)return Abort;
        if(pending)return int32_t(now-again)>=0?Send:Wait;
        if(result.count==NightResult::Steps)return Finish;
        const uint32_t duration=result.first?Phase:Settle,age=now-at;
        if(age>duration+120000)return Abort;
        if(age>=duration)return Seal;
        if(!result.first)return Wait;
        // Put the polls in the middle of each slot, clear of the common boundary exchange.
        uint32_t interval=intervals[result.count];
        return interval && age>=interval*result.rows[result.count].polls+interval/2 && age<=Phase-20000?Poll:Wait;
    }
    bool seal(uint32_t now,int remaining){
        if(due(now)!=Seal || remaining<=0 || remaining>30000)return false;
        if(!result.first)result.first=remaining;
        else{
            auto& r=result.rows[result.count++];
            r.span=now-at;r.last=remaining;
        }
        at=again=now;pending=true;sampled=false;
        return true;
    }
    void delivered(uint32_t now,bool ok,unsigned blocks,uint32_t ms){
        misses=ok?0:misses+1;
        if(pending){pending=!ok;again=now+20000;return;}
        if(!measuring())return;
        auto& r=result.rows[result.count];
        ++r.polls;r.radioMs+=ms;r.blocks+=blocks;
        if(ok){++r.replies;if(blocks)++r.withMotion;}
    }
};
}
