// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "journey_archive.h"
#include "map_sheet.h"

namespace badge::history {
// This player reads the displayed posterior and its weighted positions.
// A historical frame never enters the live receiver or the ride meter.
class Playback {
    Page camera{};
    unsigned n=0,loaded=UINT32_MAX;
    uint32_t painted=0;
public:
    Snapshot sample;
    unsigned cursor=0;
    bool running=false;
    void start(unsigned count){n=count;cursor=0;loaded=UINT32_MAX;running=n>1;camera={};}
    void input(Target t){
        if(!n)return;
        if(t.tap==Tap::Seek){
            cursor=uint64_t(std::clamp(int(t.i)-10,0,459))*(n-1)/459;running=false;
        }else if(t.tap==Tap::Player){
            if(t.i==1){
                running=!running && n>1;
                if(running && cursor+1==n)cursor=0;
            }else{
                running=false;
                if(t.i==0 && cursor)--cursor;
                if(t.i==2 && cursor+1<n)++cursor;
            }
        }
    }
    bool due(uint32_t now){
        if(!running || now-painted<1000 || cursor+1>=n)return false;
        ++cursor;return true;
    }
    bool needsRead()const{return cursor!=loaded;}
    void complete(bool ok,uint32_t now){
        loaded=ok?cursor:UINT32_MAX;painted=now;
        if(!ok || cursor+1>=n)running=false;
    }
    // Centre only on a recorded estimate. Never bridge a missing forecast.
    template<class Map> void paint(CardInk& ink,bool ok,Map map){
        auto& h=sample.h;
        bool visible=ok && (h.flags&4);
        if(visible){
            field::V p{float(h.x),float(h.y)};
            auto xy=camera.scale?camera.pixel(p):field::V{};
            if(!camera.scale || xy.x<84 || xy.x>456 || xy.y<175 || xy.y>680)
                camera={h.x,h.y,16,0,1,0,0,0,0};
            ServiceLabels safe;
            safe.marker=markerBox(camera,p);safe.header=112;safe.bottom=752;
            map(ink,camera,safe);
            sample.each([&](float x,float y,float weight){
                auto a=camera.pixel({x,y});
                if(!(a.x>6 && a.x<534 && a.y>124 && a.y<744))return;
                int r=std::clamp(int(sqrtf(std::min(weight,1.f))*12),1,6);
                ink.box(lroundf(a.x)-r,lroundf(a.y)-r,2*r+1,2*r+1);
            });
            auto a=camera.pixel(p);int x=lroundf(a.x),y=lroundf(a.y);
            for(int i=-13;i<=13;++i){
                int edge=int(sqrtf(169-i*i));
                for(int j=-edge;j<=edge;++j){
                    if(i*i+j*j>80 || i*i+j*j<20)ink.pixel(x+i,y+j);
                    else ink.fb[(539-x-i)*120+((y+j)>>3)]&=~(128>>((y+j)&7));
                }
            }
            for(int x=0;x<540;++x){memset(ink.fb+x*120,0,14);memset(ink.fb+x*120+94,0,26);}
        }else{
            ink.clear();ink.text(102,432,24,ok?"No recorded position":"Snapshot unavailable");
        }
        ink.text(32,26,16,"REPLAY   /   AS RECORDED");outline(ink,Back);ink.text(468,46,32,"<");
        char line[52];
        if(ok && h.utc){
            time_t stamp=h.utc;tm t{};
            if(gmtime_r(&stamp,&t) && std::strftime(line,sizeof(line),"%d %b  %H:%M:%S UTC",&t))ink.text(32,57,24,line);
        }
        if(visible && h.predicted>=0){
            snprintf(line,sizeof(line),"%ld km/h",lroundf(h.predicted*.36f));ink.text(319,57,24,line,440);
        }
        ink.box(32,104,476,2);ink.box(32,752,476,2);
        snprintf(line,sizeof(line),"%u / %u",cursor+1,n);ink.text(32,770,16,line);
        const char* state=!ok?"Read error":!visible?"Gap":h.flags&128?"Marker only":h.flags&2?"Partial":h.flags&8?"Timetable":"";
        ink.text(508-int(strlen(state))*8,770,16,state);
        int x=40+(n>1?unsigned(uint64_t(cursor)*459/(n-1)):0);
        ink.box(40,824,460,3);ink.box(x-5,811,11,29);
        const char* labels[]={"Previous",running?"Pause":cursor+1==n?"Restart":"Play","Next"};
        for(unsigned i=0;i<3;++i){auto r=callButton(i);outline(ink,r);ink.text(r.x+75-int(strlen(labels[i]))*6,r.y+24,24,labels[i]);}
    }
};
}
