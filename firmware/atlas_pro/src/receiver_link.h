// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
namespace badge {
// The receiver can retain its volatile rate across an ESP reset. Listen first.
struct ReceiverLink {
    static constexpr int Fast=115200;
    static constexpr int next(int b){return b==9600?Fast:b==Fast?38400:9600;}
    bool attempted=false,verified=false;
    uint32_t lastByte=0;
    bool request(int baud,bool casic,uint32_t now,uint32_t lastGood)const{
        return casic && verified && !attempted && baud!=Fast && now-lastByte>=30 && now-lastGood<950;
    }
    bool search(uint32_t now,uint32_t since,uint32_t lastGood)const{
        return now-since>=3500 && (!verified || now-lastGood>7000);
    }
    void changed(){verified=false;}
};

// Observe protocol integrity independently of fix quality. A complete empty
// GSV list is useful. A truncated group or a missing epoch breaks the cadence.
struct ReceiverWindow {
    struct Counts {
        uint32_t gga=0,rmc=0,bad=0,started=0,complete=0,tod=UINT32_MAX;
    };
    static constexpr uint32_t Guard=220,Quiet=55;
    Counts prev{},latest{};
    uint32_t start=0,first=0,last=0,priorEnd=0,rmcAt=0,lists=0;
    uint32_t epochs=0,clean=0,missed=0,incomplete=0,skyLost=0,errors=0,late=0;
    uint32_t gap=0,burst=0,lag=0,streak=0,opportunities=0,availableMs=0;
    uint32_t naps=0,slept=0,maxOver=0,retimed=0,stopReason=0;
    enum Cause {Checksum=1,Timing,Pair,Satellite,Overrun};
    bool seen=false,tracking=false,offered=false,used=false,audit=false,blocked=false;
    void reset(Counts c){
        prev=latest=c;seen=tracking=offered=used=audit=false;streak=lists=0;
    }
    bool paired()const{return latest.rmc-prev.rmc==1 && latest.gga-prev.gga==1;}
    bool sky()const{return latest.started!=prev.started && latest.started-prev.started==latest.complete-prev.complete &&
                            latest.complete-prev.complete>=lists;}
    bool intact()const{return paired() && sky() && latest.bad==prev.bad;}
    void fault(Cause reason){
        streak=0;
        if(!blocked && (used || audit)){blocked=true;stopReason=reason;}
    }
    void received(uint32_t now,Counts c){
        // A GGA can span several drains. The first bytes of the new burst
        // belong to the new second even before its checksum arrives.
        if(!seen || now-last>250){first=now;priorEnd=last;}
        if(c.bad!=latest.bad){errors+=c.bad-latest.bad;fault(Checksum);}
        if(c.gga!=latest.gga){
            bool fresh=now-first<=125 && (!tracking || first!=start);
            uint32_t edge=fresh?first:now;
            if(tracking){
                ++epochs;gap=edge-start;burst=(fresh?priorEnd:last)-start;lag=paired()?rmcAt-start:0;
                bool timed=c.tod!=UINT32_MAX && latest.tod!=UINT32_MAX;
                bool next=c.gga-latest.gga==1 && (!timed || (86400000u+c.tod-latest.tod)%86400000u==1000);
                bool regular=next && gap>=900 && gap<=1100;
                if(!regular)++missed;
                if(!paired())++incomplete;
                if(!sky())++skyLost;
                if(regular && intact() && burst<=400){++streak;++clean;}
                else if(timed && next && intact()){
                    // USB, card or display work can delay the drain of a
                    // complete burst. Relearn the phase from clean epochs.
                    streak=0;++retimed;
                }else fault(!paired()?Pair:!sky()?Satellite:latest.bad!=prev.bad?Checksum:Timing);
                lists=latest.complete-prev.complete;
            }
            tracking=true;prev=latest;start=edge;rmcAt=start;audit=used;offered=used=false;
        }
        if(c.rmc!=latest.rmc)rmcAt=now;
        last=now;latest=c;seen=true;
    }
    // Return the safe remaining interval. Limit the application to one nap per burst.
    uint32_t room(uint32_t now){
        if(blocked || used || streak<3 || !intact() || now-last<Quiet || now-start>=1000-Guard)return 0;
        uint32_t span=1000-Guard-(now-start);
        if(!offered && span>=250){offered=true;++opportunities;availableMs+=span;}
        return span;
    }
    void woke(uint32_t elapsed,uint32_t over){
        used=true;++naps;slept+=elapsed;if(over>maxOver)maxOver=over;
        if(over>Guard/2){++late;fault(Overrun);}
    }
};
}
