// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
#include <cstring>

namespace badge::history {
// This is an edit list for presentation, never a set of position observations.
// Keep the two clock domains separate: the UI uses UTC, playback uses the
// original delivery ticks (including wrap and periods of receiver sleep).
struct Station {
    enum : uint32_t {Measured=1, Timetable=2};
    char name[40]{};
    int32_t lat=0,lon=0; // E5, for local clock conversion
    uint32_t utc=0,tick=0,source=0;
    bool valid()const{
        return name[0] && !name[39] && utc && (source==Measured || source==Timetable) &&
               lat>=-9000000 && lat<=9000000 && lon>=-18000000 && lon<=18000000;
    }
};
struct Window {
    Station from,to;
    bool valid()const{return from.valid() && to.valid() && to.utc>from.utc && int32_t(to.tick-from.tick)>0;}
};
static_assert(sizeof(Window)==120);

// Collect the first and last *legs*, not the first and last train guesses.
// Replacing a selection before changing trains also replaces its bookend.
struct Leg {
    uint32_t run=0,day=0,utc=0,tick=0,sequence=UINT32_MAX,edition=0;
    uint32_t until=0;
    int16_t lag=0;
    int8_t table=-1;
    bool pinned=false;
    bool known()const{return table>=0 && day && utc;}
    uint32_t at(uint32_t stamp)const{return tick+(stamp-utc)*1000u;}
};
struct Edges {
    Leg first,last;
    bool open=false,connecting=false;
    uint32_t begin=0,end=0;
    bool dated=false;
    void add(const FlightRow& r){
        // Types 24/25 are model outputs. Time, identities and locations in
        // these rows play no part in choosing a start or end station.
        if(r.kind!=1 && r.kind!=2 && r.kind!=4)return;
        if(!r.utc || (dated && int32_t(r.ms-end)<0))return; // e.g. a delayed phone measurement
        if(!dated){begin=r.ms;dated=true;}
        end=r.ms;
        if(open)last.until=r.utc;
        if(r.kind==4 && (r.flags&96)){
            if(open && !first.known())first=last;
            connecting=(r.flags&96)==64;open=false;return;
        }
        const bool pin=r.kind==4 && (r.flags&1);
        if(pin)connecting=false;
        if(connecting || r.line> -3 || !r.date || (!pin && (!(r.flags&2) || (open && last.pinned))))return;
        if(open && !pin && last.run==r.station && last.day==r.date && last.table==-3-r.line)return;
        last={};last.table=-3-r.line;last.run=r.station;last.day=r.date;
        last.utc=last.until=r.utc;last.tick=r.ms;last.pinned=pin;
        if(pin){
            last.sequence=r.tod;
            last.edition=uint32_t(uint16_t(r.course))<<16 | r.spread;
            if((r.flags&16) && r.delay!=INT16_MIN)last.lag=r.delay;
        }
        open=true;
    }
    const Leg& origin()const{return first.known()?first:last;}
};
}
