// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "journey_input.h"
#include "trip_screens.h"

namespace badge::history {
inline void playKey(Timeline& c,Target t){
    if(t.tap==Tap::Player && t.i==1){
        c.paused=!c.paused;c.skip=Timeline::None;
    }else if(t.tap==Tap::Seek){
        if(t.i<5){c.rate=t.i;c.skip=Timeline::None;}
        else if(!c.finished && !c.error){c.skip=t.i==5?Timeline::NextFix:Timeline::NextTrain;c.paused=false;}
    }
}
inline void controls(CardInk& ink,const Timeline& c,unsigned fixes,unsigned reports,unsigned actions,unsigned unresolved){
    header(ink,"Replay controls");
    auto button=[&](HitRect r,const char* s,bool active=false){
        outline(ink,r,active?6:2);
        ink.text(r.x+r.w/2-6*int(strlen(s)),r.y+r.h/2-12,24,s);
    };
    char line[52];time_t stamp=c.utc();tm civil{};
    if(c.priming)snprintf(line,sizeof(line),"Opening  %u%%",c.progress());
    ink.text(32,138,24,c.error?"Read error":c.finished?"End of ride":c.paused?"Paused":
        c.priming?line:c.skip==Timeline::NextTrain?"Seeking next train":c.skip?"Seeking next fix":"Playing");
    if(stamp && gmtime_r(&stamp,&civil) && std::strftime(line,sizeof(line),"%d %b  %H:%M:%S UTC",&civil))
        ink.text(32,184,32,line);
    ink.box(32,256,476,2);
    ink.text(32,286,16,"SPEED");
    for(unsigned i=0;i<5;++i){
        snprintf(line,sizeof(line),"%ux",c.speeds[i]);button(playbackKey(i),line,i==c.rate && !c.skip);
    }
    ink.text(32,450,16,"FAST FORWARD");
    button(playbackKey(5),"Next fix",c.skip==Timeline::NextFix);
    button(playbackKey(6),"Next train",c.skip==Timeline::NextTrain);
    ink.box(32,618,476,2);
    ink.text(32,654,16,"RECORDED INPUTS");
    snprintf(line,sizeof(line),"%u fix%s   %u sky report%s",fixes,fixes==1?"":"es",reports,reports==1?"":"s");ink.text(32,698,24,line);
    snprintf(line,sizeof(line),"%u rider action%s",actions,actions==1?"":"s");ink.text(32,738,24,line);
    if(unresolved){snprintf(line,sizeof(line),"%u unresolved selection%s",unresolved,unresolved==1?"":"s");ink.text(32,784,24,line);}
    button(callButton(0),"Map");
    button(callButton(1),c.error || c.finished?"Restart":c.paused?"Play":"Pause");
    button(callButton(2),"Stop");
}
}
