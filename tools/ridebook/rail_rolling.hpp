// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_kinematics.hpp"
#include <cstdint>

namespace ridebook {
// Signed accelerometer contrast after phone handling attenuation. Adjacent
// blocks share carriage and handset noise. Use a fractional log likelihood
// per three seconds. Vibration supplies neither a speed nor a direction.
struct RollingNoise {
    float power=.35f,scaleMps=4,searchMemoryS=120;
    float logRatio(float score,float speed)const{
        float v2=speed*speed;
        return power*score*(v2/(v2+scaleMps*scaleMps)-.5f);
    }
    float ratio(float score,float speed)const{return expf(logRatio(score,speed));}
    float retain(float seconds)const{return expf(-seconds/searchMemoryS);}
};

// Keep ten minutes of original intervals across graph and timetable reads.
// A cursor belongs to one reconstruction, never to the Bluetooth sender.
class RollingTrace {
    static constexpr unsigned Slots=200;
    struct Block {uint32_t end,request;float score;unsigned through;};
    Block history[Slots];
    unsigned leg=1,count=0,next=0;
    unsigned oldest()const{return count>Slots?count-Slots:0;}
public:
    static constexpr uint32_t Step=3000;
    struct Cursor {unsigned leg=0,next=0;};
    bool current(Cursor cursor)const{return cursor.leg==leg;}
    void clear(){++leg;count=next=0;}
    void add(uint32_t end,uint32_t request,float score,unsigned width=0){
        history[count%Slots]={end,request,score,width};
        if(next==count)++next;
        ++count;
    }
    // A replacement discards all service clocks. An expansion keeps the
    // old ones, even if a previous reconstruction is still in progress.
    void prepare(bool replace){
        next=oldest();
        if(replace)for(unsigned i=next;i<count;++i)history[i%Slots].through=0;
    }
    bool pending()const{return next<count;}
    template<class Apply> bool resume(unsigned width,Apply apply){
        // At most one successful clock update between UI and UART checks.
        next=std::max(next,oldest());
        while(pending()){
            auto& b=history[next++%Slots];
            unsigned first=b.through;
            b.through=width;
            if(first<width && apply(b.end,b.request,b.score,first))return true;
        }
        return false;
    }
    template<class Apply> bool drain(Cursor& cursor,Apply apply)const{
        if(cursor.leg!=leg)cursor={leg,0};
        cursor.next=std::max(cursor.next,oldest());
        bool used=false;
        while(cursor.next<count){
            auto& b=history[cursor.next++%Slots];
            used=apply(b.end,b.request,b.score);
        }
        return used; // Application status of the latest block in the input row.
    }
};

// A switch can have many exits. Their common measured speed histories
// depend only on receiver root and motion rank, independent of geometry.
// Keep the log factors separate from the satellite grid: an older motion
// packet and a later satellite epoch can arrive in either order.
template<unsigned Roots> class RollingRanks {
    float logs[Roots][MotionLaw::Cells];
    bool active=false;
    float at=0;
public:
    RollingTrace::Cursor cursor;
    RollingNoise noise;
    void clear(){active=false;cursor={};}
    float weight(float t)const{return active && t>=at?noise.retain(t-at):0;}
    float log(unsigned root,int cell)const{return logs[root][cell];}
    template<class Speeds> bool add(float t,float score,Speeds speeds){
        if(!std::isfinite(score) || fabsf(score)>1)return false;
        if(!score || !(noise.power>0))return true;
        float keep=active && t>at?noise.retain(t-at):1;
        if(active && t<at)score*=noise.retain(at-t);
        bool used=false;
        for(unsigned root=0;root<Roots;++root){
            // Every root is fixed until a receiver or geometry rebuild.
            auto& row=logs[root];
            if(!active)std::fill_n(row,MotionLaw::Cells,0.f);
            else for(auto& x:row)x*=keep;
            speeds(root,[&](int i,float v){row[i]+=noise.logRatio(score,v);used=true;});
        }
        if(!active || t>at)at=t;
        active|=used;
        return used;
    }
};
}
