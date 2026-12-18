// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "endurance.h"
#include "map_sheet.h"
#include "badge_clock.h"

namespace badge::eco {
constexpr int Header=56;
// The next map time uses the panel deadline. A receiver or battery check can wake the CPU sooner.
struct Snapshot {
    GpsClock clock;
    int64_t utc;
    int zone;
    const WorldZones& zones;
    uint32_t remaining;
    void label(char (&out)[6],uint32_t ahead)const{
        int64_t stamp=utc+ahead/1000;
        clock.format(out,stamp,zone<0?0:zones.offset(zone,stamp));
        if(!*out && ahead)std::snprintf(out,sizeof(out),"+%um",std::min(999u,1+unsigned((ahead-1)/60000)));
        if(!*out)std::strcpy(out,"--:--");
    }
    void header(CardInk& ink,bool sleeping,bool usb,const char* replay=nullptr)const{
        SheetInk pen{ink};pen.white(0,0,540,Header+2);ink.box(0,Header-2,540,2);
        char at[6],next[6];label(at,0);label(next,remaining);
        for(int y=-15;y<=15;++y)for(int x=-15;x<=15;++x)
            if(x*x+y*y<=225 && (x-8)*(x-8)+(y+6)*(y+6)>196)pen.dot(29+x,28+y);
        ink.text(57,16,24,at);
        if(sleeping){
            ink.text(132,16,24,"> Next map");ink.text(267,16,24,next);
            if(zone<0 && clock.known)ink.text(338,20,16,"UTC");
        }else ink.text(135,16,24,replay?replay:usb?"Unplug to nap":"Endurance",372);
        outline(ink,{378,12,52,32});ink.text(388,20,16,"BOOT");ink.text(439,20,16,replay?"Terrain":"Live map",536);
    }
    // Sample the same retained railway as the displayed train. Never join two
    // forecasts with a straight chord across a loop or a gap in the atlas.
    template<class Predict> unsigned trail(CardInk& ink,const Page& page,const LabelFrames& names,
                                          int rows,field::V current,Predict predict)const{
        SheetInk pen{ink};HitRect reserved[5]={markerBox(page,current)};unsigned count=1;
        auto clear=[&](HitRect r){
            if(r.x<3 || r.x+r.w>537 || r.y<Header+4 || r.y+r.h>=rows-3 || names.touches(r))return false;
            for(unsigned i=0;i<count;++i)if(overlaps(reserved[i],r))return false;
            return true;
        };
        for(uint32_t dt:{remaining,remaining/2}){
            field::Pose f;if(!dt || !predict(dt,f))continue;
            auto diamond=markerBox(page,f.p,10);if(!clear(diamond))continue;
            int x=diamond.x+10,y=diamond.y+10;
            HitRect spots[]={{x+12,y-11,54,22},{x-66,y-11,54,22},{x-27,y-35,54,22},{x-27,y+13,54,22}};
            for(auto r:spots)if(clear(r)){
                reserved[count++]=diamond;reserved[count++]=r;
                for(int a=-10;a<=10;++a)for(int b=-10;b<=10;++b){int d=abs(a)+abs(b);if(d<=10)pen.dot(x+a,y+b,d>=6 && d<=8);}
                pen.white(r.x,r.y,r.w,r.h);char t[6],tag[8];label(t,dt);
                std::snprintf(tag,sizeof(tag),"~%s",t);ink.text(r.x+3,r.y+3,16,tag,r.x+r.w);break;
            }
        }
        if(count>1)for(uint32_t dt=6000;dt<remaining;dt+=6000){
            field::Pose f;if(!predict(dt,f))break;
            auto r=markerBox(page,f.p,3);if(!clear(r))continue;
            pen.white(r.x,r.y,7,7);ink.box(r.x+2,r.y+2,3,3);
        }
        return count/2;
    }
};
}
