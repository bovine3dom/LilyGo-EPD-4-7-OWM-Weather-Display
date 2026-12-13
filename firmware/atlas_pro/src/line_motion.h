// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/field_atlas/motion_horizon.hpp"
#include "../../../tools/ridebook/leg_speed.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace badge {
// Clock and chainage belong to the last measured fix. Painting and waking never advance the anchor.
struct Coast {bool ok=false;float chain=0,speed=0;int dir=0;bool speedKnown=false;};
struct LineMotion {
    int line=-1,dir=0;float chain=0,mps=0;uint32_t at=0;float sigma=0;
    void observe(int id,float s,float lateral2,int direction,float speed,bool measured,uint32_t now,float radius=150,float uncertainty=0){
        if(id!=line || s<0 || lateral2>radius*radius){*this={};if(id<0 || s<0 || lateral2>radius*radius)return;}
        if(!measured || !std::isfinite(speed) || speed<0 || speed>130)return;
        if(!direction && speed>2){if(line!=id || !dir || now-at>3500){*this={};return;}direction=dir;}
        int d=direction?direction:dir;
        float dt=(now-at)*.001f;
        float v=speed<.5f?0:line==id && dir==d && dt>0 && dt<4?mps+(speed-mps)*(dt/(1.4f+dt)):speed;
        line=id;dir=d;chain=s;mps=v;at=now;sigma=uncertainty;
    }
    Coast predict(int id,uint32_t now,float length,const ridebook::LineLimits* limits=nullptr)const{
        if(id<0 || line!=id || (!dir && mps>0) || !(length>0))return {};
        float age=(now-at)*.001f,t=std::min(age,field::UnassistedSeconds);
        auto p=limits && dir?ridebook::LegSpeed::coast(mps,t,*limits->direction(dir),dir*chain):
                              ridebook::LegSpeed::Point{mps*t,mps};
        float s=chain+dir*p.metres;
        bool supported=age<=field::UnassistedSeconds && s>=0 && s<=length;
        return {true,std::clamp(s,0.f,length),supported?p.mps:0,dir,supported};
    }
};
}
