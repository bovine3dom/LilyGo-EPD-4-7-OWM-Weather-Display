// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace badge::card {
// Write-only telemetry. This store has its own PSRAM buffer, no filesystem
// calls, and no authority to allocate, select or score a route.
class RouteAudit {
public:
    enum Search : uint8_t { Moving=1, Station, Page, Pin, Select };
    enum Failure : uint8_t { Ok, NoMatch, SearchRead, MotionRead, DetailRead, StationRead, Interrupted };
    enum Window : uint8_t { Complete, Chronology, NoLayer, Terminal, CallRead, Unmapped,
        Open, Identity, Header, Missing, Uncertain, Invalid, OutsideLeg, Seam, Retain,
        SecondFork, Alternative, AltRetain, TooShort, Clock, Profile, Bind, CallLimit, Lookup, VertexLimit, Memory };
    enum Source : uint8_t { Launch=1, BadgeFix, PhoneFix, Network, Satellites, Terrain,
        Ranges, PhoneSky, PhoneTerrain, Turn, Rollback, Rolling };
    enum Flag : uint8_t { Bootstrap=4, Late=8, Replay=16, Cold=32, Competing=64, Partial=128 };
    struct Stamp {
        uint32_t tick=0,utc=0,request=0;
        uint16_t fraction=0;
        template<class Epoch> static Stamp fix(const Epoch& e){
            return {e.ms,uint32_t(e.utc),e.request,e.fraction};
        }
    };
    struct Change {
        uint32_t generation,tick,request;
        float before,transition,after,first,second,position,localBefore,localAfter;
    };
    static_assert(sizeof(Change)==44);
    // One complete five-table station query, its page, route loads,
    // and a replay of the retained fixes and provider observations.
    static constexpr unsigned Slots=1024;
    static_assert(Slots>=(5*512+2)/3+4+3+80+32+2);
    FlightRow* buffer=nullptr;
    unsigned pending=0,peak=0,lost=0,queries=0,changes=0,loads=0,serial=0;
    uint32_t boot=0;
    uint32_t (*clock)()=nullptr;
private:
    unsigned head=0;
    FlightRow offers{};
    uint32_t offered=0;
    Stamp at;
    Search mode=Moving;
    bool firstQuery=true,manual=false;
    void put(FlightRow& r){
        r.boot=boot;r.ms=clock?clock():0;r.tod=++serial;r.date=queries;
        if(!buffer || pending==Slots){++lost;return;}
        buffer[(head+pending++)%Slots]=r;
        peak=std::max(peak,pending);
    }
    void flush(){
        if(offers.kind){put(offers);offers={};}
    }
    // Three 15-byte records. The key uses the same table and run packing
    // as CardTrain. Capture all proposals and the ranked page separately.
    template<class Match> void append(unsigned table,const Match& m,uint8_t role,bool shadow=false,unsigned sharedWith=0){
        if(offers.kind && offers.flags!=role)flush();
        if(!offers.kind){offers.kind=FlightRow::Offers;offers.listed=0;offers.flags=role;}
        auto p=reinterpret_cast<uint8_t*>(&offers)+24+15*offers.listed;
        uint32_t run=(uint32_t(table)<<26)|m.at.key.run;
        std::memcpy(p,&run,4);std::memcpy(p+4,&m.at.key.day,4);
        std::memcpy(p+8,&m.score,4);std::memcpy(p+12,&m.at.seq,2);
        p[14]=uint8_t(m.at.basis)*2+unsigned(m.repeated)+(shadow?4:0)+(sharedWith<<4);
        if(++offers.listed==3)flush();
    }
public:
    template<class Media> void drain(Media& media){
        while(pending && media.diagnostic(buffer[head])){
            head=(head+1)%Slots;--pending;
        }
    }
    void newLeg(){firstQuery=true;}
    void begin(Search origin,Stamp stamp,bool held=false){
        ++queries;mode=origin;at=stamp;offered=0;manual=held || mode==Pin || mode==Select;
    }
    template<class Match> void offer(unsigned table,const Match& m){
        ++offered;append(table,m,1);
    }
    template<class Match> void dropped(unsigned table,const Match& m){
        append(table,m,3);
    }
    template<class TrainPage,class Passage>
    void finish(const TrainPage& page,Passage& path,Failure error=Ok,unsigned overflow=0){
        flush();
        static_assert(TrainPage::Limit<16);
        uint16_t members=0;uint8_t shared[TrainPage::Limit]{};
        unsigned width=mode==Moving && !error?page.requestWidth(&members,shared):0;
        if(!error)for(unsigned j=0;j<page.n;++j)
            append(page.trains[j].source,page.trains[j].match,2,members&(1u<<j),shared[j]);
        flush();
        FlightRow r;r.kind=FlightRow::Search;r.utc=at.utc;
        r.station=at.tick;r.x=int32_t(at.request);r.y=path.generation();
        r.age=offered;r.chain=overflow;r.prior=error?0:int32_t(page.total);
        r.speed=at.fraction;r.planned=error?0:page.skipped;
        r.predicted=error?-1:int(page.status);
        r.flags=mode|(firstQuery?128:0)|(manual?64:0);firstQuery=false;
        r.sigma=error;r.groups=path.branches();r.listed=error?0:page.n;r.view=width;
        // The SD roster format holds six clocks. A host stress test
        // with more clocks uses the text diagnostics instead.
        if(path.branches()>6){++lost;return;}
        uint32_t keys[12]{};
        for(unsigned i=0;i<path.branches();++i){
            auto key=path.branch(i).trip.selected;
            keys[2*i]=uint32_t(key.run);keys[2*i+1]=key.date;
        }
        if(path.branches()>2){
            FlightRow extra;extra.kind=FlightRow::Roster;extra.flags=1;extra.listed=path.branches()-2;
            extra.station=path.generation();
            std::memcpy(reinterpret_cast<uint8_t*>(&extra)+28,keys+4,8*extra.listed);put(extra);
        }
        // Bytes 54..69 are free in the search summary.
        std::memcpy(reinterpret_cast<uint8_t*>(&r)+54,keys,16);
        put(r);
    }
    template<class Train>
    void window(const Train& t,unsigned slot,unsigned branches,unsigned first,unsigned calls,
                unsigned used,Window reason,bool fallback,bool readError=false){
        ++loads;
        FlightRow r;r.kind=FlightRow::Window;r.flags=reason;r.sigma=slot;r.groups=branches;
        r.station=uint32_t(t.key().run);r.x=t.key().date;r.y=t.match.at.seq;r.chain=first;
        r.prior=calls;r.age=used;r.view=fallback|(readError?2:0);put(r);
    }
    void evidence(Source source,Stamp stamp,uint8_t flags,const Change& c,unsigned samples=0,unsigned pair=0){
        ++changes;
        FlightRow r;r.kind=FlightRow::Odds;r.flags=source;r.sigma=flags;r.utc=stamp.utc;
        r.groups=std::min(255u,samples);r.view=pair;
        auto p=reinterpret_cast<uint8_t*>(&r)+24;
        std::memcpy(p,&c,sizeof c);std::memcpy(p+44,&stamp.fraction,2);
        put(r);
    }
};
static_assert(offsetof(FlightRow,kind)==70 && offsetof(FlightRow,station)==24);
}
