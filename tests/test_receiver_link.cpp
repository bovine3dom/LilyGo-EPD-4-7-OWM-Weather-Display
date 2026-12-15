// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/receiver_link.h"
#include <cassert>
using namespace badge;
static void link(){
    ReceiverLink l;
    int b=9600;
    for(int i=0;i<3;i++)b=l.next(b);
    assert(b==9600 && l.next(9600)==115200);
    assert(!l.search(3499,0,0) && l.search(3500,0,0));
    assert(!l.request(9600,true,120,0));
    l.verified=true;l.lastByte=1030;
    assert(!l.request(9600,true,1040,1030) && !l.request(9600,false,1090,1030));
    assert(!l.request(115200,true,1090,1030) && l.request(38400,true,1090,1030));
    assert(!l.search(5100,0,1000) && l.search(8100,0,1000));
    l.attempted=true;l.changed();
    assert(l.search(5500,2000,1999)); // failed switch: search despite a recent old-rate sentence
    l.verified=true;
    assert(!l.request(9600,true,8000,7900));
}
struct Session {
    ReceiverWindow w;ReceiverWindow::Counts c;uint32_t t=0xfffff500;
    void epoch(bool gsv=true,bool rmc=true,uint32_t step=1000){
        t+=1000;w.received(t,c);w.received(t+2,c);++c.gga;c.tod=(c.tod+step)%86400000;
        w.received(t+5,c);
        c.started+=2;c.complete+=gsv?2:1;
        w.received(t+40,c);
        if(rmc)++c.rmc;
        w.received(t+70,c);
    }
    Session(){
        c.tod=86397000;w.reset(c);
        for(int i=0;i<3;i++){epoch();assert(!w.room(t+150));}
        epoch();assert(w.clean==3 && w.burst==70 && !w.room(t+100) && w.room(t+125)==655);
        assert(w.room(t+180)==600 && w.opportunities==1 && w.lag==70 && !w.room(t+790));
    }
};
int main(){
    link();
    Session a;a.w.woke(653,0);assert(!a.w.room(a.t+200));
    a.epoch();assert(a.w.room(a.t+130)==650 && !a.w.blocked);
    a.w.woke(651,1);a.t+=180;a.epoch();assert(a.w.missed==1 && !a.w.room(a.t+130));
    // A one-second gap in receiver time with a delayed application
    // drain requires a new phase. An unresolved loss still stops naps.
    assert(!a.w.blocked && a.w.retimed==1);
    a.epoch();a.epoch();assert(!a.w.room(a.t+130));
    a.epoch();assert(a.w.room(a.t+130));
    a.w.woke(645,0);a.epoch(true,true,2000);
    assert(a.w.blocked && a.w.stopReason==ReceiverWindow::Timing);
    a.w.reset(a.c);assert(a.w.blocked);
    Session unknown;unknown.w.woke(645,0);unknown.t+=200;unknown.c.tod=UINT32_MAX;
    ++unknown.c.gga;unknown.w.received(unknown.t+1000,unknown.c);
    assert(unknown.w.blocked && unknown.w.stopReason==ReceiverWindow::Timing);
    // Two good seconds waiting in the same UART buffer share the
    // application timestamp. Both retain their pair and list boundaries.
    Session backlog;backlog.w.woke(500,0);backlog.t+=2000;
    for(int i=0;i<2;++i){
        auto& c=backlog.c;auto& w=backlog.w;
        ++c.gga;c.tod+=1000;w.received(backlog.t,c);
        c.started+=2;c.complete+=2;w.received(backlog.t,c);
        ++c.rmc;w.received(backlog.t,c);
    }
    assert(!backlog.w.blocked && !backlog.w.incomplete && !backlog.w.skyLost);
    assert(backlog.w.retimed==2 && !backlog.w.room(backlog.t+150));
    for(int i=0;i<3;i++)backlog.epoch();
    assert(backlog.w.room(backlog.t+150));
    Session b;b.epoch(false);assert(!b.w.room(b.t+130));b.epoch();assert(b.w.skyLost==1 && b.w.clean==4);
    Session c;c.epoch(true,false);assert(!c.w.room(c.t+140));c.epoch();assert(c.w.incomplete==1);
    Session d;d.w.woke(720,120);assert(d.w.blocked && d.w.late==1);
    Session e;e.w.woke(640,0);++e.c.bad;e.w.received(e.t+990,e.c);assert(e.w.blocked);
    Session f;f.epoch(true,true,2000);assert(!f.w.room(f.t+130) && f.w.missed==1);
    Session lost;lost.w.woke(645,0);lost.epoch(false);lost.epoch();assert(lost.w.blocked);
    assert(lost.w.stopReason==ReceiverWindow::Satellite && d.w.stopReason==ReceiverWindow::Overrun && e.w.stopReason==ReceiverWindow::Checksum);
    Session g;g.w.reset(g.c);g.epoch();assert(!g.w.room(g.t+150));
}
