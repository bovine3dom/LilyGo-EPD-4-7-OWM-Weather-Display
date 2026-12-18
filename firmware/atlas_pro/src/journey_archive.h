// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "trip_screens.h"
#include "ride_flight.h"
#include <memory>
#include <new>

namespace badge::history {
// Index verified recorder locations. The snapshot and all its weighted
// points are in the same commit, even on a segment or session boundary.
struct Ref {uint32_t folder,file,offset,checksum;};
static_assert(sizeof(Ref)==16);
// Physical boundaries, in delivery order. A segment rotation keeps its folder;
// a card retry starts a new one. The last offset is exclusive.
struct Span {uint32_t folder,first,begin,last,end;};
struct Sources {
    static constexpr unsigned Slots=60;
    uint32_t count=0,overflow=0,betweenSeconds=0;
    Span spans[Slots]{};
    void add(uint32_t folder,uint32_t file,uint32_t at,unsigned rows){
        if(!rows || overflow)return;
        if(!count || spans[count-1].folder!=folder){
            if(count==Slots){overflow=1;return;}
            spans[count++]={folder,file,at,file,at};
        }
        auto& s=spans[count-1];s.last=file;s.end=at+rows*sizeof(FlightRow);
    }
    bool valid()const{
        if(!count || count>Slots || overflow)return false;
        for(unsigned i=0;i<count;++i){auto s=spans[i];
            if(!s.folder || !s.first || s.first>s.last || s.begin%sizeof(FlightRow) || s.end%sizeof(FlightRow) ||
               s.begin>=(1u<<20) || !s.end || s.end>(1u<<20) || (s.first==s.last && s.begin>=s.end))return false;
        }
        return true;
    }
};
class Index {
    static constexpr unsigned Slots=256;
    struct Block {Block* next=nullptr;Ref entries[Slots];};
    Block *first=nullptr,*last=nullptr;
    uint32_t count=0;
public:
    Sources sources;
    Edges edges;
    Window window;
    uint32_t visible=0,missed=0,startUtc=0,startTick=0;
    Index()=default;Index(const Index&)=delete;Index& operator=(const Index&)=delete;
    ~Index(){reset();}
    void reset(){
        while(first){auto p=first;first=p->next;free(p);}
        sources={};edges={};window={};last=nullptr;count=visible=missed=startUtc=startTick=0;
    }
    unsigned size()const{return count;}
    void batch(uint32_t folder,uint32_t file,uint32_t offset,const FlightRow* rows,unsigned n){
        sources.add(folder,file,offset,n);
        for(unsigned i=0;i<n;++i){
            auto& r=rows[i];edges.add(r);if(r.kind!=FlightRow::Forecast)continue;
            if(!visible && !(r.flags&4))continue;
            if(count%Slots==0){
                auto mem=ps_malloc(sizeof(Block));if(!mem){++missed;continue;}
                auto block=new(mem) Block;
                if(last)last->next=block;else first=block;
                last=block;
            }
            last->entries[count%Slots]={folder,file,uint32_t(offset+i*sizeof(FlightRow)),r.crc};
            if(!count){startUtc=r.utc;startTick=r.ms;}
            ++count;if(r.flags&4)++visible;
        }
    }
    template<class Emit> bool each(Emit emit)const{
        unsigned left=count;
        for(auto p=first;p;p=p->next){
            unsigned used=std::min(left,Slots);if(!emit(p->entries,used*sizeof(Ref)))return false;
            left-=used;
        }
        return !left;
    }
};
// One fixed header per journey, followed by seekable references. Names
// survive a timetable change. Verify the inner TRP1 record independently.
struct Header {
    static constexpr unsigned Bytes=4096,Magic=0x314a5452; // RTJ1
    uint32_t tag=Magic,sequence=0,token=0,frames=0,visible=0,missed=0;
    uint8_t summary[ridebook::MaxRecord]{};
    char names[MeasuredStops::Slots][40]{};
    uint8_t align=0;
    Sources sources;
    Window window; // former reserved bytes; zero means use the original recording
    uint32_t noService=0; // skip a full card scan when the recorder found no key
    uint8_t reserved[Bytes-33-sizeof(summary)-sizeof(names)-sizeof(sources)-sizeof(window)]{};
    uint32_t crc=0;
    uint32_t check()const{return ridebook::record_crc(reinterpret_cast<const uint8_t*>(this),Bytes-4);}
    bool build(ridebook::Identity id,const ridebook::RideMeter& end,const MeasuredStops& stops,const Index& index,uint32_t nonce){
        memset(summary,0,sizeof(summary));memset(names,0,sizeof(names));
        sequence=id.sequence;token=nonce;frames=index.size();visible=index.visible;missed=index.missed;sources=index.sources;
        auto n=ridebook::encode_record(summary,sizeof(summary),end,id,stops.visits,stops.n,stops.excess);
        if(!n)return false;
        window=index.window.valid()?index.window:stops.measured;noService=!index.edges.last.known();
        memcpy(names,stops.names,stops.n*sizeof(names[0]));crc=check();return true;
    }
    bool fromFlash(unsigned seq,uint32_t nonce,const uint8_t* bytes,unsigned n,const Index& index){
        if(!ridebook::valid_record(bytes,n) || !index.sources.valid())return false;
        sequence=seq;token=nonce;frames=index.size();visible=index.visible;missed=index.missed;sources=index.sources;
        window=index.window;noService=!index.edges.last.known();
        memcpy(summary,bytes,n);memcpy(summary+8,&sequence,4);
        auto sum=ridebook::record_crc(summary,n-4);memcpy(summary+n-4,&sum,4);
        for(unsigned i=0;i<summary[6];++i)snprintf(names[i],sizeof(names[i]),"Stop %u",i+1);
        crc=check();return true;
    }
    bool valid(unsigned seq,uint64_t size)const{
        if(tag!=Magic || !sequence || sequence!=seq || visible>frames || size!=Bytes+uint64_t(frames)*sizeof(Ref) ||
           check()!=crc || !ridebook::valid_record(summary,ridebook::u16(summary+4)) || ridebook::u32(summary+8)!=seq)return false;
        for(unsigned i=0;i<summary[6];++i)if(names[i][39])return false;
        return true;
    }
};
static_assert(sizeof(Header)==Header::Bytes && offsetof(Header,crc)==Header::Bytes-4);
static_assert(offsetof(Header,sources)==2664 && offsetof(Sources,spans)==12 && sizeof(Span)==20);
static_assert(offsetof(Header,window)==3876);
struct Snapshot {
    static constexpr unsigned Max=48;
    FlightRow h,points[Max];
    static bool valid(const FlightRow& r){
        return r.tag==0x31474c52 && r.crc==ridebook::record_crc(reinterpret_cast<const uint8_t*>(&r),offsetof(FlightRow,crc));
    }
    bool check(Ref ref)const{
        if(!valid(h) || h.kind!=FlightRow::Forecast || h.crc!=ref.checksum || h.groups>Max)return false;
        if((h.flags&4) && (h.x==INT32_MIN || h.y==INT32_MIN))return false;
        if(h.flags&128)return !h.groups;
        if(h.groups!=(h.run+3u)/4)return false;
        for(unsigned i=0;i<h.groups;++i){auto& p=points[i];
            if(!valid(p) || p.kind!=FlightRow::Points || p.boot!=h.boot || p.ms!=h.ms || p.utc!=h.utc ||
               p.groups!=h.groups || p.sigma!=i || p.listed!=std::min(4u,h.run-i*4))return false;
        }
        return true;
    }
    template<class Point> void each(Point point)const{
        for(unsigned i=0;i<h.groups;++i)for(unsigned j=0;j<points[i].listed;++j){
            float v[3];memcpy(v,reinterpret_cast<const uint8_t*>(&points[i])+16+12*j,sizeof(v));
            if(std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) && v[2]>0)point(v[0],v[1],v[2]);
        }
    }
};
}
