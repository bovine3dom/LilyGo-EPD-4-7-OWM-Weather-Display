// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "battery_trial.h"
#include "trip_screens.h"

namespace badge {
template<class C> void drawTrial(C& c,const trial::Result& measured,const trial::SleepResult& sleep,
                                  unsigned focus,bool enabled,const char* status,bool resume=false,unsigned complete=0){
    header(c,"Battery test");
    if(focus==2)outline(c,Back,4);
    if(measured.valid() || complete){
        unsigned limit=measured.valid()?trial::Steps:complete;
        c.text(32,125,16,limit==trial::Steps?"LAST AWAKE TEST   /   MEAN BATTERY POWER (mW)":"SAVED STAGES   /   MEAN BATTERY POWER (mW)");
        for(unsigned i=0;i<trial::Loads;++i){
            char v[16];constexpr unsigned column=(trial::Loads+1)/2;int x=i<column?32:278,y=154+int(i%column)*28;
            auto load=trial::Load(i);int mw=measured.mean(load,limit);if(mw<0)std::snprintf(v,sizeof(v),"%s",measured.skipped(load,limit)?"skip":"--");else std::snprintf(v,sizeof(v),"%d",mw);
            c.text(x,y,16,trial::Settings[i].name,x+160);c.text(x+168,y,16,v,x+228);
        }
    }else{
        c.text(32,140,24,"One train. Two map scales.");
        c.text(32,196,16,"The same movement repeats on every pass.");
        c.text(32,238,16,"Compare 2, 10 and 25 updates per second.");
        c.text(32,280,16,"Test radios, light, card reads, pans and sleep.");
        c.text(32,354,24,"Set the badge down.");
        c.text(32,405,16,"Use battery power. Leave the screen as it is.");
        c.text(32,447,16,"The test counts as a GPS gap in your ride.");
    }
    char s[60]="38 minutes awake, then 90 minutes asleep.";
    if(sleep.valid()){
        int ma=sleep.tenthsMa();
        if(ma<0)std::snprintf(s,sizeof(s),"Sleep: %d mAh in 90 min (gauge limit)",int(sleep.before-sleep.after));
        else std::snprintf(s,sizeof(s),"Sleep: %d mAh in 90 min  (~%d.%d mA)",int(sleep.before-sleep.after),ma/10,ma%10);
    }
    c.box(32,529,476,1);c.text(32,552,16,s);c.text(32,614,16,status);
    if(enabled){
        outline(c,Keep,focus==0?4:2);outline(c,SaveButton,focus==1?4:2);
        c.text(52,695,24,resume?"Resume test":"Full: ~2 h 10");c.text(288,695,24,"Sleep: 90 min");
    }
    foot(c,"Tap S3: next    Hold S3: open","Start at 30% or more. Results stay on the badge.");
}
// The band is composed only on entry or a scripted pan. A counting clock here would itself cost power.
template<class C> void trialBand(C& c,unsigned step){
    char label[32];std::snprintf(label,sizeof(label),"BATTERY TEST    %u / %u",step+1,trial::Steps);
    c.text(32,858,16,label,366);c.text(32,891,24,trial::Settings[trial::Plan[step]].name,366);
    outline(c,TestStop);c.text(400,884,24,trial::Plan[step]==trial::TouchOff?"Use S3":"Stop");
}
template<class C> void drawTrialSleep(C& c){
    header(c,"Battery sleep test",false);c.text(32,172,32,"Asleep");
    c.text(32,255,24,"Wakes after 90 minutes.");
    c.text(32,315,24,"BOOT ends the test early.");
}
}
