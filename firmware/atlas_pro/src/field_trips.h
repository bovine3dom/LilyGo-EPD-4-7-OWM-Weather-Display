// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include "../../../tools/ridebook/device_schedule.hpp"
#include <memory>
namespace badge {
struct OnLine {int line=-1;Location loc{};float cost=INFINITY;};
// An empty search is a missed observation. The pilot (-1) is a real timetable, not an unknown line.
inline int observedLine(int prior,Location pilot,OnLine here,OnLine nearest){
    if(prior<0 && pilot.s>=0)return prior;
    if(here.line>=0 && (here.cost<75*75 || here.cost<nearest.cost+25*25))return prior;
    if(nearest.line>=0)return nearest.line;
    return pilot.s>=0?-1:prior;
}
class FieldTrips {
    struct Drop {void operator()(uint8_t* p)const{free(p);}};
    using Ptr=std::unique_ptr<uint8_t,Drop>;
    std::unique_ptr<ridebook::LineLimits[]> speeds;
    Ptr knots,platforms;
    Ptr data,selected;size_t bytes=0;unsigned n=0,namesAt=0,namesCount=0;int current=-1;
    const uint8_t* entry(unsigned i)const{return data.get()+8+68*i;}
    const uint8_t* path(unsigned i)const{return data.get()+val<uint32_t>(entry(i)+48);}
    unsigned points(unsigned i)const{return val<uint32_t>(entry(i)+52);}
    static field::V xy(const uint8_t* p){return {float(val<int32_t>(p)),float(val<int32_t>(p+4))};}
    static float s(const uint8_t* p){return val<float>(p+8);}
public:
    bool begin(const uint8_t* b,size_t len){
        speeds.reset();knots.reset();platforms.reset();
        n=0;if(!b || len<9 || std::memcmp(b,"ZLB1",4))return false;
        bytes=val<uint32_t>(b+4);if(bytes<88 || bytes>1600000)return false;
        data.reset(static_cast<uint8_t*>(ps_malloc(bytes)));
        if(!data || tinfl_decompress_mem_to_mem(data.get(),bytes,b+8,len-8,TINFL_FLAG_PARSE_ZLIB_HEADER)!=bytes)return false;
        auto raw=data.get(),tail=raw+bytes-12;
        unsigned count=val<uint16_t>(raw+4);if(memcmp(raw,"JNY1",4) || val<uint16_t>(raw+6)!=68 || !count || count>128 ||
            bytes<20+68*count || memcmp(tail,"STN1",4))return false;
        namesAt=val<uint32_t>(tail+4);namesCount=val<uint32_t>(tail+8);
        if(namesAt>bytes-12 || namesCount>40000 || namesAt+36*namesCount!=bytes-12)return false;
        for(unsigned j=0;j<namesCount;++j)if(raw[namesAt+j*36+35] || (j && val<uint32_t>(raw+namesAt+j*36)<=val<uint32_t>(raw+namesAt+(j-1)*36)))return false;
        size_t end=8+68*count;
        for(unsigned i=0;i<count;++i){
            auto e=entry(i);unsigned off=val<uint32_t>(e+48),np=points(i),a=val<uint32_t>(e+56),z=val<uint32_t>(e+60),size=val<uint32_t>(e+64);
            if(!memchr(e,0,32) || off!=end || off>namesAt || np<2 || np>(namesAt-off)/12 || a!=off+12*np ||
               z>namesAt-a || !z || size<34 || size>350000)return false;
            end=a+z;auto p=path(i);if(s(p)!=0)return false;
            for(unsigned j=1;j<np;++j)if(!(s(p+12*j)>s(p+12*(j-1))))return false;
        }
        if(end!=namesAt)return false;
        n=count;return true;
    }
    unsigned count()const{return n;}int active()const{return current;}
    const ridebook::LineLimits* limits(int which)const{
        return speeds && which<int(n)?speeds.get()+(which<0?n:unsigned(which)):nullptr;
    }
    // The last speed sheet belongs to the pilot. Verify both geometry
    // identities before publishing a strip to any timetable or picker.
    bool loadLimits(const uint8_t* src,size_t len,uint32_t bookCrc,Part pilot){
        using Strip=ridebook::SpeedStrip;
        if(!n || !src || !pilot.p || pilot.len<24 || len<9 || std::memcmp(src,"ZLB1",4))return false;
        size_t size=val<uint32_t>(src+4),header=18+4*(n+2);
        if(size<header || size>32768)return false;
        Ptr raw(static_cast<uint8_t*>(ps_malloc(size)));
        auto p=raw.get();
        if(!p || tinfl_decompress_mem_to_mem(p,size,src+8,len-8,TINFL_FLAG_PARSE_ZLIB_HEADER)!=size ||
           val<uint32_t>(p)!=ridebook::record_crc(pilot.p,pilot.len) || std::memcmp(p+4,"SPE1",4) ||
           val<uint32_t>(p+8)!=ridebook::record_crc(p+12,size-12) || val<uint32_t>(p+12)!=bookCrc ||
           val<uint16_t>(p+16)!=n+1)return false;
        auto offset=[&](unsigned i){return val<uint32_t>(p+18+4*i);};
        unsigned total=offset(n+1);
        if(offset(0) || total>(size-header)/8 || header+8*total!=size)return false;
        unsigned capacity=2*(3*total+n+1);
        Ptr storage(static_cast<uint8_t*>(ps_malloc(capacity*sizeof(Strip::Knot))));
        std::unique_ptr<ridebook::LineLimits[]> lines(new(std::nothrow) ridebook::LineLimits[n+1]);
        if(!storage || !lines)return false;
        auto next=new(storage.get()) Strip::Knot[capacity];
        for(unsigned i=0;i<=n;++i){
            unsigned lo=offset(i),hi=offset(i+1);
            if(hi<=lo || hi>total)return false;
            auto spans=p+header+8*lo;
            float end=i<n?length(i):val<float>(pilot.p+pilot.len-4);
            if(val<float>(spans+8*(hi-lo-1))!=end)return false;
            for(bool rev:{false,true}){
                if(!(rev?lines[i].back:lines[i].forward).build(spans,hi-lo,rev,next))return false;
                next+=Strip::capacity(hi-lo);
            }
        }
        knots=std::move(storage);speeds=std::move(lines);return true;
    }
    // PLT2: field CRC, pilot path CRC, section count, byte offsets.
    bool loadTracks(const uint8_t* src,size_t len,uint32_t bookCrc,Part pilot){
        if(!n || !src || !pilot.p || len<9 || std::memcmp(src,"ZLB1",4))return false;
        size_t size=val<uint32_t>(src+4),start=14+2*(n+2);
        if(size<start || size>65535)return false;
        Ptr raw(static_cast<uint8_t*>(ps_malloc(size)));auto p=raw.get();
        if(!p || tinfl_decompress_mem_to_mem(p,size,src+8,len-8,TINFL_FLAG_PARSE_ZLIB_HEADER)!=size ||
           std::memcmp(p,"PLT2",4) || val<uint32_t>(p+4)!=bookCrc ||
           val<uint32_t>(p+8)!=ridebook::record_crc(pilot.p,pilot.len) || val<uint16_t>(p+12)!=n+1 ||
           val<uint16_t>(p+14))return false;
        size_t left=start;
        for(unsigned i=0;i<=n;++i){
            size_t right=start+val<uint16_t>(p+16+2*i);
            if(right<left || right>size || !ridebook::TrackTable{p+left,p+right}.valid())return false;
            left=right;
        }
        if(left!=size)return false;
        platforms=std::move(raw);return true;
    }
    ridebook::TrackTable tracks(int which)const{
        if(!platforms || which>=int(n))return {};
        auto dir=platforms.get()+14,start=dir+2*(n+2);
        auto k=dir+2*(which<0?n:unsigned(which));
        return {start+val<uint16_t>(k),start+val<uint16_t>(k+2)};
    }
    float length(int i)const{return unsigned(i)<n?s(path(i)+12*(points(i)-1)):0;}
    const char* title(int i)const{return unsigned(i)<n?(const char*)entry(i):"Zürich-Chur";}
    const char* station(uint32_t id)const{
        if(!n)return nullptr;
        unsigned l=0,h=namesCount;while(l<h){unsigned m=(l+h)/2;if(val<uint32_t>(data.get()+namesAt+36*m)<id)l=m+1;else h=m;}
        if(l==namesCount)return nullptr;
        auto p=data.get()+namesAt+36*l;return val<uint32_t>(p)==id?(const char*)p+4:nullptr;
    }
    struct Table {Ptr data;ridebook::Timetable tt;};
    bool inspect(int which,Table& table,const uint8_t* pilot,size_t plen)const{
        if(which<0)return table.tt.load(pilot,plen,limits(which),tracks(which));
        if(unsigned(which)>=n)return false;
        auto e=entry(which);unsigned z=val<uint32_t>(e+60),raw=val<uint32_t>(e+64);
        table.data.reset(static_cast<uint8_t*>(ps_malloc(raw)));
        if(!table.data)table.data.reset(static_cast<uint8_t*>(malloc(raw)));
        return table.data && tinfl_decompress_mem_to_mem(table.data.get(),raw,data.get()+val<uint32_t>(e+56),z,TINFL_FLAG_PARSE_ZLIB_HEADER)==raw && table.tt.load(table.data.get(),raw,limits(which),tracks(which));
    }
    void use(int which,Table&& table,ridebook::Timetable& tt){tt=std::move(table.tt);selected=std::move(table.data);current=which;}
    bool open(int which,ridebook::Timetable& tt,const uint8_t* pilot,size_t plen){
        Table t;if(!inspect(which,t,pilot,plen))return false;use(which,std::move(t),tt);return true;
    }
    OnLine on(unsigned i,field::V p,field::V course,float speed,int lastDir,float radius=170,
              const ridebook::RunPlan& run={})const{
        OnLine best;if(i>=n)return best;auto e=entry(i);
        if(p.x<val<int32_t>(e+32)-radius || p.y<val<int32_t>(e+36)-radius || p.x>val<int32_t>(e+40)+radius || p.y>val<int32_t>(e+44)+radius)return best;
        bool directed=speed>2 && field::dot(course,course)>.8f;
        // A service can use only part of the polyline. At a reversal the
        // same track occurs twice, once in each compass direction.
        float lo=0,hi=length(i);int forward=0;
        if(run.n>=2){
            lo=run.stop(0).chain;hi=run.stop(run.n-1).chain;
            forward=hi>lo?1:-1;if(forward<0)std::swap(lo,hi);
            lo=std::max(0.f,lo);hi=std::min(hi,length(i));
        }
        auto a=path(i);unsigned np=points(i);for(unsigned j=1;j<np;++j,a+=12){
            if(s(a)>hi)break;
            if(s(a+12)<lo)continue;
            auto start=xy(a);auto end=xy(a+12);
            if(p.x<std::min(start.x,end.x)-radius || p.x>std::max(start.x,end.x)+radius ||
               p.y<std::min(start.y,end.y)-radius || p.y>std::max(start.y,end.y)+radius)continue;
            auto d=end-start;float physical=field::norm(d);if(physical<.1f)continue;
            auto u=d*(1/physical);float t=std::clamp(field::dot(p-start,u),0.f,physical);
            if(forward){float m=physical/(s(a+12)-s(a));
                t=std::clamp(t,std::max(0.f,(lo-s(a))*m),std::min(physical,(hi-s(a))*m));}
            auto err=p-(start+u*t);float d2=field::dot(err,err),alignment=field::dot(course,u);
            if(d2>radius*radius)continue;
            float cost=d2+(directed?std::max(0.f,1-alignment*alignment)*4000:0);
            if(directed && alignment*forward<0)cost+=-alignment*forward*4000;
            if(cost<best.cost)best={int(i),{s(a)+(s(a+12)-s(a))*t/physical,directed?(fabsf(alignment)>.55f?(alignment>0?1:-1):0):lastDir,d2},cost};
        }
        return best;
    }
    // The tracker can identify a railway from several offset measurements.
    // Use its position only to locate that railway. Project the original GPS
    // sample onto it to measure progress, including the lateral uncertainty.
    OnLine supported(int preferred,field::V raw,field::V course,float speed,const field::Pose& track)const{
        if(speed<8 || track.edge<0 || (track.state!=field::Tracked && track.state!=field::Coasting) ||
           field::dot(course,track.d)<.90f)return {};
        auto rail=on(preferred,track.p,course,speed,0,45);
        if(rail.line<0)rail=nearest(track.p,course,speed,45);
        if(rail.line<0 || !rail.loc.dir)return {};
        auto sample=on(rail.line,raw,course,speed,0,400);
        if(sample.line<0 || sample.loc.dir!=rail.loc.dir || fabsf(sample.loc.s-rail.loc.s)>120)return {};
        return sample;
    }
    Location band(int i,const RailBand& b)const{
        if(unsigned(i)>=n)return {};
        auto p=path(i);return alongRail(points(i),[&](unsigned j){return s(p+12*j);},[&](unsigned j){return xy(p+12*j);},b);
    }
    OnLine nearest(field::V p,field::V course,float speed,float radius=170)const{
        OnLine best;
        for(unsigned i=0;i<n;++i){auto at=on(i,p,course,speed,0,radius);
            if(at.line>=0 && (!best.loc.dir || at.loc.dir || speed<2) && at.cost<best.cost)best=at;}
        return best;
    }
    field::Pose pose(int i,float chain,int dir,float speed,field::State state)const{
        if(unsigned(i)>=n)return {};
        auto p=path(i);unsigned l=0,h=points(i)-1;chain=std::clamp(chain,0.f,s(p+12*h));
        while(h-l>1){unsigned m=(l+h)/2;if(s(p+12*m)<=chain)l=m;else h=m;}
        auto a=p+12*l,b=a+12;auto d=xy(b)-xy(a);auto u=d*(1/field::norm(d));
        return {xy(a)+d*((chain-s(a))/(s(b)-s(a))),u*float(dir),speed,-1,state};
    }
};
}
