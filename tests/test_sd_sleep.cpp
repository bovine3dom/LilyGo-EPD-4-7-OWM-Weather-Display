// SPDX-License-Identifier: GPL-3.0-only
#include <Arduino.h>
#include <cassert>
#include <cstdio>
#include <cstring>

enum { LOW, HIGH, INPUT, INPUT_PULLUP, INPUT_PULLDOWN, OUTPUT };
static unsigned mode[48],level[48],actions;
static void digitalWrite(unsigned pin,unsigned value){
    assert((pin==12 && value==HIGH) || (pin==14 && value==LOW));
    ++actions;level[pin]=value;
}
static void pinMode(unsigned pin,unsigned m){
    assert(pin==12 || pin==13 || pin==14 || pin==21);
    if(pin==12)assert(m==INPUT_PULLUP || (m==OUTPUT && level[pin]==HIGH));
    else{
        assert(mode[12]==OUTPUT && level[12]==HIGH);
        if(m==OUTPUT)assert(pin==14 && level[pin]==LOW);
    }
    ++actions;mode[pin]=m;
}
static unsigned digitalRead(unsigned pin){
    return mode[pin]==OUTPUT?level[pin]:unsigned(mode[pin]==INPUT_PULLUP);
}
#include "../firmware/atlas_pro/src/sd_sleep_probe.h"

using Probe=badge::card::SleepProbe;
static void restored(){
    assert(mode[12]==INPUT_PULLUP && mode[13]==INPUT && mode[14]==INPUT && mode[21]==INPUT);
}
int main(){
    Probe p;
    mode[12]=INPUT_PULLUP;mode[13]=mode[14]=mode[21]=INPUT;
    p.begin(0,true);
    p.arm(0);p.begin(10,false);
    p.arm(0);p.begin(1200000,true);
    assert(!p.active && !p.armed && !actions);
    uint32_t start=UINT32_MAX-54000;
    p.arm(start-20);p.begin(start,true);
    assert(p.active && !actions);
    const unsigned pins[]={8,8,8,10,11,8,8,8};
    for(unsigned i=0;i<16;++i){
        unsigned step=i/2;
        if(!step || step==7)restored();
        else{
            assert(mode[12]==OUTPUT && mode[14]==(step==1?INPUT:OUTPUT));
            assert(mode[13]==(step==5?INPUT_PULLDOWN:step==3 || step==4?INPUT_PULLUP:INPUT));
            assert(mode[21]==(step==5?INPUT_PULLDOWN:step==4?INPUT_PULLUP:INPUT));
        }
        p.sample(start+(i+1)*10000,true,uint16_t(-42),uint16_t(-38),4120);
        auto& r=p.data[i];
        assert(r.current==-42 && r.average==-38 && r.levels==pins[step] && r.elapsed==(i+1)*10000);
    }
    assert(!p.active && p.n==16 && !strcmp(p.state,"complete"));restored();
    p.stop("interrupted");p.begin(10,true);
    assert(!p.active && p.n==16 && !strcmp(p.state,"complete"));
    for(unsigned k=0;k<16;++k){
        p.arm(0);p.begin(1,true);
        for(unsigned i=0;i<k;++i)p.sample(i*10000+10001,true,uint16_t(-5),uint16_t(-6),4100);
        if(k%3==0)p.stop("interrupted");
        else p.sample(170000,k%3==1,k%3==1?-1:0,0,4100);
        assert(!p.active && p.n==k && !strcmp(p.state,k%3?"guard":"interrupted"));
        restored();
    }
    puts("SD sleep: 8 phases, pin direction, signed currents, one-shot, wrap, guards and early wake passed.");
}
