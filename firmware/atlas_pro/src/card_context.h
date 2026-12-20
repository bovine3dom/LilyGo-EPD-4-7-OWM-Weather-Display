// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"
#include "../../../tools/ridebook/route_card.hpp"
#include "../../../tools/ridebook/rail_fusion.hpp"

namespace badge::card {
// Each spatial or context table retains its current page. Validate the
// complete layout and both object identities before following any rows.
template<unsigned Max> class RoutePages {
    static constexpr unsigned Page=4096;
    struct Buffer {
        uint32_t first,n,loaded;
        uint16_t size,cap;
        alignas(4) uint8_t bytes[Page];
    } tables[Max];
    MapBytes file;
    uint32_t seed=0;unsigned tablesUsed=0;
    const char* data=nullptr;
    bool ok=false;
public:
    unsigned reads=0,limit=UINT32_MAX;
    unsigned rows(unsigned k)const{return ok && k<tablesUsed?tables[k].n:0;}
    const uint8_t* open(RideFiles f,unsigned source,const ObjectRef& ref,const char* magic,
                        const char* tag,const unsigned (&widths)[Max]){
        ok=false;reads=0;data=tag;tablesUsed=Max;
        if(!ref.bytes || !f.open(f.ctx,3,ref,file) || file.len!=ref.bytes)return nullptr;
        auto p=tables[0].bytes;
        if(!file.get(0,p,Page) || memcmp(p,magic,4) || sd::le16(p+4)!=1 || sd::le16(p+6)!=Max ||
           !RideLookup::matches(p+8,f.refs->curves[source]) || !RideLookup::matches(p+40,f.refs->times[source]) ||
           sd::le32(p+72) || (seed=sd::crc32(p,Page-4))!=sd::le32(p+Page-4))return nullptr;
        uint64_t next=1;
        for(unsigned j=0;j<Max;++j){
            auto& t=tables[j];auto q=p+84+j*12;
            t.first=sd::le32(q);t.n=sd::le32(q+4);t.size=sd::le16(q+8);t.cap=sd::le16(q+10);
            t.loaded=0;
            if(t.first!=next || t.size!=widths[j] || t.cap!=(Page-16)/t.size)return nullptr;
            next+=(uint64_t(t.n)+t.cap-1)/t.cap;
        }
        ok=next*Page==file.len;return ok?p:nullptr;
    }
    // A view stays valid until the next access to this table or open().
    const uint8_t* block(unsigned k,uint32_t at,unsigned n){
        if(!ok || k>=tablesUsed)return nullptr;
        auto& t=tables[k];
        uint32_t page=t.first+at/t.cap;
        unsigned offset=at%t.cap;
        if(at>=t.n || n>t.n-at || n>t.cap-offset)return nullptr;
        if(t.loaded!=page){
            if(reads>=limit)return nullptr;
            ++reads;t.loaded=0;auto q=t.bytes;
            if(!file.get(page*Page,q,Page) || memcmp(q,data,4) || sd::le32(q+4)!=page ||
               sd::le16(q+8)!=k || sd::le16(q+10)!=std::min<uint32_t>(t.cap,t.n-at+offset) ||
               sd::crc32(q,Page-4,seed)!=sd::le32(q+Page-4))return nullptr;
            t.loaded=page;
        }
        return t.bytes+12+offset*t.size;
    }
    bool copy(unsigned k,uint32_t at,unsigned rows,void* out){
        if(k>=tablesUsed)return false;
        auto& t=tables[k];auto p=static_cast<uint8_t*>(out);
        if(!ok || at>t.n || rows>t.n-at)return false;
        while(rows){
            unsigned n=std::min<unsigned>(rows,t.cap-at%t.cap);
            auto q=block(k,at,n);if(!q)return false;
            memcpy(p,q,n*t.size);
            p+=n*t.size;at+=n;rows-=n;
        }
        return true;
    }
};

class ContextCard:public RoutePages<5> {
    uint32_t original=0;
public:
    enum Table {Profiles,Heights,Cover,Calls,Tracks};
    bool open(RideFiles f,unsigned source){
        if(!f.refs || !f.open || source>=RideRefs::Tables)return false;
        constexpr unsigned widths[]={16,2,8,12,1};
        auto p=RoutePages::open(f,source,f.refs->context[source],"RCX1","RXD1",widths);
        if(!p || sd::le32(p+76)!=12800)return false;
        original=sd::le32(p+80);return original<=rows(Profiles);
    }
    bool published(unsigned id)const{return id<original;}
};

// Fixed PSRAM budget per branch. Unsupported rail heights stay unknown.
// An alignment change invalidates both incident platform approaches.
class ContextWindow {
    static constexpr unsigned Max=ridebook::Timetable::MaxStations,Capacity=16384,Step=12800;
    uint8_t rails[Max*(7+32*ridebook::PlatformTracks::Stride)];
    unsigned bytes=0,points=0;
    struct Knot {unsigned offset,n,first,extent;} knots[Max-1];
    int16_t levels[Capacity];
    uint8_t exposure[Max],timing[7*Max];
    ridebook::MeetService service{};
    bool valid=false,busy=false;
public:
    void clear(){valid=busy=false;points=bytes=0;}
    bool ready()const{return valid;}
    ridebook::TrackTable tracks()const{return valid?ridebook::TrackTable{rails,rails+bytes,true}:ridebook::TrackTable{};}
    const ridebook::MeetService* traffic()const{return valid && busy?&service:nullptr;}
    bool calls(ContextCard& card,uint32_t first,const ridebook::Anchor* anchors,unsigned n,
               const sd::CurveLeg* primary,const sd::CurveLeg* legs,ridebook::RunKey key,uint64_t tag){
        clear();
        if(n<2 || n>Max || first>UINT32_MAX-n)return false;
        for(unsigned i=0;i<n;++i){
            uint8_t row[12];
            if(!card.copy(ContextCard::Calls,first+i,1,row))return false;
            bool in=i && primary[i-1].shapeId()!=legs[i-1].shapeId();
            bool out=i+1<n && primary[i].shapeId()!=legs[i].shapeId();
            if(i+1<n){
                exposure[i]=out?0:row[4];
                auto p=timing+7*i;
                if(out)memset(p,0,7);else memcpy(p,row+5,7);
                busy|=exposure[i]!=0;
            }
            uint32_t offset=sd::le32(row);
            if(!offset || in || out)continue;
            auto p=rails+bytes;memcpy(p,&anchors[i].chain,4);
            if(!card.copy(ContextCard::Tracks,offset,3,p+4) || p[4]<2 || p[4]>32 ||
               !card.copy(ContextCard::Tracks,offset+3,p[4]*ridebook::PlatformTracks::Stride,p+7))return false;
            bytes+=ridebook::TrackTable::size(p);
        }
        service={tag,key,exposure,n-1,timing};
        return valid=ridebook::TrackTable{rails,rails+bytes,true}.valid();
    }
    template<class Emit> bool profile(ContextCard& card,unsigned j,const sd::CurveLeg& leg,Emit emit){
        uint8_t row[16];unsigned id=leg.shapeId(),length=leg.shapeCm();
        if(!valid || !card.copy(ContextCard::Profiles,id,1,row) || sd::le32(row)!=length ||
           card.published(id)==leg.inferred() || !length || length>UINT32_MAX-Step)return false;
        unsigned lo=leg.startCm(),hi=lo+leg.lengthCm(),first=lo/Step,last=(hi+Step-1)/Step;
        unsigned n=last-first+1,base=sd::le32(row+4);
        auto& k=knots[j];k={};
        if(n<=Capacity-points){
            if(base>UINT32_MAX-last || !card.copy(ContextCard::Heights,base+first,n,levels+points))return false;
            k={points,n,first*Step,length};points+=n;
        }
        auto start=sd::le32(row+8),count=sd::le32(row+12);
        if(leg.inferred())return !count; // The router supplies exact boundaries.
        if(!count || count>100000 || start>UINT32_MAX-count)return false;
        // A publisher shape can cross a continent. Seek to the first
        // intersecting span and clip both ends to this station pair.
        unsigned left=0,right=count;
        while(lo && left<right){
            auto m=(left+right)/2;
            if(!card.copy(ContextCard::Cover,start+m,1,row))return false;
            if(sd::le32(row)<=lo)left=m+1;else right=m;
        }
        unsigned previous=lo;
        for(unsigned i=left;i<count;++i){
            if(!card.copy(ContextCard::Cover,start+i,1,row))return false;
            auto end=sd::le32(row);unsigned kmh=sd::le16(row+4),kind=row[6];
            if(end<=previous || end>length || (kmh && (kmh<5 || kmh>450)) || kind>2 || row[7])return false;
            emit(std::min(hi,end)-lo,kmh,kind);previous=end;
            if(end>=hi)return true;
        }
        return false;
    }
    float height(unsigned j,unsigned cm)const{
        if(!valid || j>=service.legs)return NAN;
        auto k=knots[j];if(!k.n || cm<k.first || cm>k.extent)return NAN;
        unsigned i=std::min(k.n-2,(cm-k.first)/Step),a=k.first+i*Step,b=std::min(k.extent,a+Step);
        if(cm>b || a>=b)return NAN;
        int x=levels[k.offset+i],y=levels[k.offset+i+1];
        if((cm!=b && x==INT16_MIN) || (cm!=a && y==INT16_MIN))return NAN;
        float z=x+(y-x)*(float(cm-a)/(b-a));
        return z>=-500 && z<=7000?z:NAN;
    }
};
}
