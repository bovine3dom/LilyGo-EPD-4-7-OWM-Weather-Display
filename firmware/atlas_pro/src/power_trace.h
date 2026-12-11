// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
namespace badge {
// Battery-side observations. Cumulative work counters let a host compare complete intervals.
struct Work {uint32_t paints=0,clears=0,bases=0,drawMs=0;};
struct PowerPoint {
    uint32_t ms,frames;Work work;int16_t mv,ma,avg,remaining;
    int8_t supply,gps,fix,light,panel,view,event,bench;
};
// Explicit bench command only. Hold the menu and light constant; use 90 s per GPS state.
struct Bench {
    enum Phase {Idle,Armed,On1,Off,On2};
    Phase phase=Idle;uint32_t since=0;
    void arm(uint32_t now){if(phase==Idle){phase=Armed;since=now;}}
    void update(uint32_t now,bool battery,bool usb,bool safe){
        if(!safe){phase=Idle;return;}
        if(phase==Armed){if(now-since>=120000)phase=Idle;else if(battery){phase=On1;since=now;}return;}
        if(phase<On1)return;
        if(!battery || usb){phase=Idle;return;}
        if(now-since>=90000){phase=phase==On1?Off:phase==Off?On2:Idle;since=now;}
    }
};
template<unsigned N> struct PowerTrace {
    PowerPoint rows[N];unsigned at=0,count=0;
    void add(PowerPoint r){rows[at]=r;at=(at+1)%N;if(count<N)++count;}
    template<class F> void each(F f)const{for(unsigned i=0;i<count;++i)f(rows[(at+N-count+i)%N]);}
};
}
