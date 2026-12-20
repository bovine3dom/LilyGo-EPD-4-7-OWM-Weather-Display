// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "station_card.hpp"

namespace ridebook::sd {
// This layer supplies a position on the source curve. Its output is never a measured station event.
enum class PathStatus { Ok, Missing, Uncertain, Invalid, OutsideLeg };
struct CurvePosition { int32_t latE6=0, lonE6=0; };
enum class FixStatus { Ok, NoMatch, Ambiguous, AtWindowEdge, TooWide, Invalid };
struct LocatedFix { uint32_t progressCm=0; float lateralMetres=0; };
struct CurveVertex { int32_t y=0,x=0; uint32_t cm=0; };
class RouteCard;
class CurveLeg {
    friend class RouteCard;
    const RouteCard* owner=nullptr;
    uint32_t epoch=0,first=0,count=0,length=0,lo=0,hi=0,bracket=0,second=0,shape=0;
    CurveVertex a{},b{};
    const CurveVertex* local=nullptr;
    bool cached=false,routed=false,split=false;
  public:
    bool startsWindow()const{return split;}
    bool inferred()const{return routed;}
    bool paired()const{return second!=0;}
    uint32_t lengthCm() const {return hi-lo;}
    uint32_t startCm()const{return lo;}
    uint32_t shapeId()const{return shape;}
    uint32_t shapeCm()const{return length;}
    // For retained paths only. The caller owns the vertices and can
    // sample a point and its tangent together, without a card session.
    const CurveVertex* chord(uint32_t progress)const{
        if(!local || progress>lengthCm())return nullptr;
        uint32_t a=0,b=count-1;
        while(a+1<b){
            auto mid=(a+b)/2;
            if(local[mid].cm<lo+progress)a=mid;else b=mid;
        }
        return local+a;
    }
};
class RouteCard {
    static constexpr unsigned Page=4096,Payload=4080;
    enum Table { Sections, Patterns, Marks, Shapes, Points, Ranges, Limits, Tables };
    struct Tab {uint32_t off=0,n=0;uint16_t size=0,cap=0;};
    struct Section {uint32_t vehicle,service;uint16_t at,n;uint32_t pattern;};
    Tab tab[Tables];alignas(4) uint8_t buf[Page]{};
    // Consecutive calls usually use the same section or its successor.
    // Keep an index, never a pointer into the single shared page.
    uint32_t lastVehicle=0,lastCall=0,upper=0;
    uint32_t page=UINT32_MAX,seed=0,epoch=0,firstRouted=UINT32_MAX,shortWeight=0;bool ok=false,waypoints=false;
    static bool span(uint32_t p,uint32_t n,uint32_t total){return p<=total && n<=total-p;}
    static int32_t wrap(int32_t v){return v>180000000?v-360000000:v< -180000000?v+360000000:v;}
    static int32_t scaled(int32_t delta,uint32_t num,uint32_t den){
        int64_t p=int64_t(delta)*num;return int32_t((p+(p<0?-int64_t(den/2):int64_t(den/2)))/den);
    }
    template<class Read> const uint8_t* row(Read& rd,Table t,uint32_t i){
        const auto a=tab[t];if(!ok || i>=a.n)return nullptr;
        auto z=i/a.cap,pg=a.off+z;
        if(page!=pg){page=UINT32_MAX;++reads;
            if(!rd(pg,buf) || std::memcmp(buf,"RGD1",4) || le32(buf+4)!=pg || le16(buf+8)!=t ||
               le16(buf+10)!=std::min<uint32_t>(a.cap,a.n-z*a.cap) || crc32(buf,Page-4,seed)!=le32(buf+Page-4))return nullptr;
            page=pg;
        }
        return buf+12+(i%a.cap)*a.size;
    }
    template<class Read> bool section(Read& rd,uint32_t i,Section& s){
        auto p=row(rd,Sections,i);if(!p)return false;
        s={le32(p),le32(p+4),le16(p+8),le16(p+10),le32(p+12)};
        return s.n>=2 && unsigned(s.at)+s.n-1<=65535 && s.pattern<tab[Patterns].n;
    }
    template<class Read> bool vertex(Read& rd,const CurveLeg& l,uint32_t k,CurveVertex& v){
        if(k>=l.count)return false;
        if(l.local){v=l.local[k];return true;}
        auto p=row(rd,Points,l.first+k);if(!p)return false;
        v={int32_t(le32(p)),int32_t(le32(p+4)),le32(p+8)};
        return v.y>=-90000000 && v.y<=90000000 && v.x>=-180000000 && v.x<=180000000 && v.cm<=l.length &&
               (k || !v.cm) && (k+1<l.count || v.cm==l.length);
    }
    template<class Read> bool lower(Read& rd,const CurveLeg& l,uint32_t d,uint32_t& j){
        uint32_t low=1,high=l.count-1;
        while(low<high){auto mid=low+(high-low)/2;CurveVertex v;if(!vertex(rd,l,mid,v))return false;
            if(v.cm<d)low=mid+1;else high=mid;}
        j=low;return true;
    }
  public:
    uint32_t reads=0;
    bool annotated()const{return ok && tab[Ranges].off;}
    float shorterPrior()const{return shortWeight*.0001f;}
    void remove(){ok=false;upper=0;page=UINT32_MAX;if(!++epoch)++epoch;}
    // The local atlas manifest supplies both hashes. A new station object has a new object hash.
    template<class Read> bool open(Read& rd,uint64_t bytes,const uint8_t (&edition)[32],const uint8_t (&station)[32]){
        remove();reads=1;tab[Ranges]=tab[Limits]={};
        if(bytes>1ull<<30 || !rd(0,buf) || std::memcmp(buf,"RGP1",4) || le16(buf+4)!=1 ||
           std::memcmp(buf+8,edition,32) || std::memcmp(buf+40,station,32) || (seed=crc32(buf,Page-4))!=le32(buf+Page-4))return false;
        auto error=le32(buf+72),radius=le32(buf+76),gap=le32(buf+80);
        if(error<100 || error>10000 || !radius || radius>1000 || !gap || gap>10000)return false;
        unsigned tables=le16(buf+6);
        if(tables!=Ranges && tables!=Tables)return false;
        constexpr unsigned widths[]={16,12,8,12,12,8,8};uint64_t next=1;
        for(unsigned i=0;i<tables;++i){auto p=buf+84+12*i;auto &a=tab[i];a={le32(p),le32(p+4),le16(p+8),le16(p+10)};
            if(a.off!=next || a.size!=widths[i] || a.cap!=Payload/a.size)return false;
            next+=(uint64_t(a.n)+a.cap-1)/a.cap;
        }
        // The extension identifies the original curves, routing graph and speed input.
        // Old editions have a zero-filled header tail and only publisher geometry.
        firstRouted=UINT32_MAX;shortWeight=0;waypoints=false;
        auto ext=buf+84+12*tables;
        if(!std::memcmp(ext,"OSM1",4)){
            firstRouted=le32(ext+4);
            if(firstRouted>tab[Shapes].n)return false;
            if(!std::memcmp(ext+104,"ALT1",4)){
                shortWeight=le32(ext+108);waypoints=!std::memcmp(ext+112,"VIA1",4);
                if(shortWeight<100 || shortWeight>9900)return false;
            }
        }
        if(tables==Tables && (firstRouted==UINT32_MAX || tab[Ranges].n!=tab[Shapes].n-firstRouted))return false;
        return ok=(bytes==next*Page);
    }
    template<class Read> PathStatus leg(Read& rd,const Run& run,unsigned call,CurveLeg& out,uint8_t& flags){
        out={};flags=0;if(!ok)return PathStatus::Invalid;
        if(run.count<2 || call>=unsigned(run.count)-1 || unsigned(run.section)+run.count-1>65535)return PathStatus::OutsideLeg;
        uint32_t absolute=run.section+call,lo=0,hi=tab[Sections].n;Section s{};
        auto before=[&](){return s.vehicle<run.vehicle || (s.vehicle==run.vehicle && s.at<=absolute);};
        if(upper && lastVehicle==run.vehicle && lastCall+1==absolute){
            lo=upper;
            // Seek the same upper bound as the binary search. Fall back
            // to the remaining range if several sections start together.
            for(unsigned n=0;n<2 && lo<hi;++n){
                if(!section(rd,lo,s))return PathStatus::Invalid;
                if(!before()){hi=lo;break;}
                ++lo;
            }
        }
        while(lo<hi){auto mid=lo+(hi-lo)/2;if(!section(rd,mid,s))return PathStatus::Invalid;
            if(before())lo=mid+1;else hi=mid;}
        if(!lo)return PathStatus::Missing;
        if(!section(rd,lo-1,s))return PathStatus::Invalid;
        upper=lo;lastVehicle=run.vehicle;lastCall=absolute;
        if(s.vehicle!=run.vehicle || s.service!=run.service || s.at<run.section || s.at>absolute || absolute+1>=uint32_t(s.at)+s.n ||
           uint32_t(s.at)+s.n>uint32_t(run.section)+run.count)return PathStatus::Missing;
        auto p=row(rd,Patterns,s.pattern);if(!p)return PathStatus::Invalid;
        auto shape=le32(p),base=le32(p+4),n=le32(p+8);
        if(n!=s.n || !span(base,n,tab[Marks].n))return PathStatus::Invalid;
        uint32_t m=base+absolute-s.at;p=row(rd,Marks,m);if(!p)return PathStatus::Invalid;
        uint32_t a=le32(p);uint8_t q=p[4];if(q>7 || p[5]||p[6]||p[7])return PathStatus::Invalid;
        p=row(rd,Marks,m+1);if(!p)return PathStatus::Invalid;uint32_t b=le32(p);
        uint32_t other=0;
        if(shortWeight && shape>=firstRouted){
            if(n!=2 || a || q)return PathStatus::Invalid;
            other=le32(p+4);
            if(waypoints){out.split=other>>31;other&=0x7fffffffu;}
            if(other && (other-1<firstRouted || other>tab[Shapes].n || other-1==shape))return PathStatus::Invalid;
        }
        p=row(rd,Shapes,shape);if(!p)return PathStatus::Invalid;
        auto first=le32(p),count=le32(p+4),length=le32(p+8);
        if(count<2 || !span(first,count,tab[Points].n) || a>=b || !length || (b>length && !(q&4)))return PathStatus::Invalid;
        if(q){flags=q;return PathStatus::Uncertain;}
        out.routed=shape>=firstRouted;out.second=other;out.shape=shape;
        if(other && length!=b)return PathStatus::Invalid;
        out.owner=this;out.epoch=epoch;out.first=first;out.count=count;out.length=length;out.lo=a;out.hi=b;return PathStatus::Ok;
    }
    template<class Read> bool alternative(Read& rd,const CurveLeg& primary,CurveLeg& out){
        out={};
        if(!ok || primary.owner!=this || primary.epoch!=epoch || !primary.second)return false;
        auto p=row(rd,Shapes,primary.second-1);if(!p)return false;
        uint32_t start=le32(p),n=le32(p+4),length=le32(p+8);
        if(n<2 || n>4097 || !span(start,n,tab[Points].n) || !length || start==primary.first)return false;
        out.owner=this;out.epoch=epoch;out.routed=true;out.split=primary.split;out.shape=primary.second-1;
        out.first=start;out.count=n;out.length=out.hi=length;
        return true;
    }
    // Report exact boundaries along the unsimplified OSM path. A zero
    // speed or cover code means the corresponding attribute is unknown.
    template<class Read,class Emit> bool profile(Read& rd,const CurveLeg& l,Emit emit){
        if(!ok || l.owner!=this || l.epoch!=epoch)return false;
        if(!annotated() || !l.routed){emit(l.lengthCm(),0,0);return true;}
        if(l.lo || l.hi!=l.length || l.shape<firstRouted)return false;
        auto p=row(rd,Ranges,l.shape-firstRouted);if(!p)return false;
        auto start=le32(p),n=le32(p+4);
        if(!n || n>8192 || !span(start,n,tab[Limits].n))return false;
        uint32_t previous=0;
        for(unsigned i=0;i<n;++i){
            p=row(rd,Limits,start+i);if(!p)return false;
            uint32_t end=le32(p);unsigned speed=le16(p+4),kind=p[6];
            if(end<=previous || end>l.length || (speed && (speed<5 || speed>450)) ||
               kind<1 || kind>2 || p[7])return false;
            emit(end,speed,kind);previous=end;
        }
        return previous==l.length;
    }
    // Copy complete chords, including both boundary chords, while the card is mounted.
    // The caller keeps this buffer alive until the next leg. A short read leaves the leg unchanged.
    template<class Read> bool retain(Read& rd,CurveLeg& l,CurveVertex* buf,unsigned capacity,unsigned& used,
                                    bool* limited=nullptr){
        if(limited)*limited=false;
        if(!ok || l.owner!=this || l.epoch!=epoch || l.local || !buf || capacity>4097)return false;
        auto full=[&](){if(limited)*limited=true;return false;};
        if(capacity<2)return full();
        uint32_t a,b;
        if(!lower(rd,l,l.lo,a) || !lower(rd,l,l.hi,b) || b<a)return false;
        if(b-a>capacity-2)return full();
        unsigned n=b-a+2;
        for(unsigned i=0;i<n;++i)
            if(!vertex(rd,l,a-1+i,buf[i]) || (i && buf[i-1].cm>=buf[i].cm))return false;
        if(buf[0].cm>l.lo || buf[n-1].cm<l.hi)return false;
        l.local=buf;l.count=n;l.cached=false;used=n;return true;
    }
    template<class Read,size_t N> bool retain(Read& rd,CurveLeg& l,CurveVertex (&buf)[N],bool* limited=nullptr){
        static_assert(N>=2 && N<=4097);
        unsigned used;
        return retain(rd,l,buf,N,used,limited);
    }
    // Project one receiver measurement onto a bounded part of an already selected, directed leg.
    // The second pass detects another plausible track occurrence (a loop, crossing, or hairpin).
    // NoMatch supplies only the lateral error. Use it to compare candidate corridors.
    template<class Read> FixStatus locateFix(Read& rd,const CurveLeg& l,CurvePosition fix,uint32_t from,uint32_t to,
                                              unsigned radiusM,LocatedFix& out){
        out={};
        if(!ok || l.owner!=this || l.epoch!=epoch || from>=to || to>l.lengthCm() || !radiusM || radiusM>750 ||
           fix.latE6< -90000000 || fix.latE6>90000000 || fix.lonE6< -180000000 || fix.lonE6>180000000)return FixStatus::Invalid;
        uint32_t lo=l.lo+from,hi=l.lo+to,first,last;
        if(!lower(rd,l,lo,first)||!lower(rd,l,hi,last)||last<first)return FixStatus::Invalid;
        if(!l.local && last-first>=128)return FixStatus::TooWide; // Bound card traffic. Retained legs stay in RAM.
        float xm=.11132f*std::cos(float(fix.latE6)*1.745329252e-8f),best=INFINITY,plausible=0;
        uint32_t chain=0;const uint32_t separated=std::max(15000u,300u*radiusM);
        for(unsigned pass=0;pass<2;++pass){
            CurveVertex a{},b{};
            if(!vertex(rd,l,first-1,a))return FixStatus::Invalid;
            for(uint32_t j=first;j<=last;++j,a=b){
                if(!vertex(rd,l,j,b) || a.cm>=b.cm)return FixStatus::Invalid;
                auto left=std::max(lo,a.cm),right=std::min(hi,b.cm);
                if(left>right)return FixStatus::Invalid;
                auto sample=[&](uint32_t d){uint32_t n=d-a.cm,den=b.cm-a.cm;
                    return CurvePosition{a.y+scaled(b.y-a.y,n,den),wrap(a.x+scaled(wrap(b.x-a.x),n,den))};};
                auto u=sample(left),v=sample(right);float x=wrap(u.lonE6-fix.lonE6)*xm,y=(u.latE6-fix.latE6)*.11132f;
                float dx=wrap(v.lonE6-u.lonE6)*xm,dy=(v.latE6-u.latE6)*.11132f,ds=dx*dx+dy*dy;
                float t=ds>0?std::clamp(-(x*dx+y*dy)/ds,0.f,1.f):0.f;
                float ex=x+t*dx,ey=y+t*dy,sq=ex*ex+ey*ey;
                uint32_t at=left+uint32_t(std::llround(double(t)*(right-left)));
                if(!pass){if(sq<best){best=sq;chain=at;}}
                else if(sq<=plausible && (std::max(chain,at)-std::min(chain,at)>separated ||
                    (!ds && std::max(chain,right)-std::min(chain,right)>separated)))return FixStatus::Ambiguous;
            }
            if(!pass){
                out.lateralMetres=std::sqrt(best);
                if(best>float(radiusM*radiusM))return FixStatus::NoMatch;
                plausible=std::min(float(radiusM),out.lateralMetres+std::min(20.f,radiusM*.5f));plausible*=plausible;
            }
        }
        if((chain==lo && from) || (chain==hi && to<l.lengthCm()))return FixStatus::AtWindowEdge;
        out.progressCm=chain-l.lo;return FixStatus::Ok;
    }
    template<class Read> PathStatus position(Read& rd,CurveLeg& l,uint32_t advanceCm,CurvePosition& out){
        out={};if(!ok || l.owner!=this || l.epoch!=epoch)return PathStatus::Invalid;
        if(advanceCm>l.lengthCm())return PathStatus::OutsideLeg;
        auto d=l.lo+advanceCm;
        if(!l.cached || d<l.a.cm || d>l.b.cm){
            // Steady movement usually stays in this bracket or crosses one more vertex.
            uint32_t i=0;CurveVertex a,b;bool found=false;
            if(l.cached && d>l.b.cm && l.bracket+2<l.count){
                i=l.bracket+1;a=l.b;if(!vertex(rd,l,i+1,b))return PathStatus::Invalid;
                found=d<=b.cm;
            }
            if(!found){uint32_t low=1,high=l.count-1;
                while(low<high){uint32_t mid=low+(high-low)/2;CurveVertex v;if(!vertex(rd,l,mid,v))return PathStatus::Invalid;
                    if(v.cm<d)low=mid+1;else high=mid;}
                i=low-1;if(!vertex(rd,l,i,a)||!vertex(rd,l,i+1,b))return PathStatus::Invalid;
            }
            if(a.cm>=b.cm || a.cm>d || b.cm<d)return PathStatus::Invalid;
            l.bracket=i;l.a=a;l.b=b;l.cached=true;
        }
        uint32_t num=d-l.a.cm,den=l.b.cm-l.a.cm;
        out={l.a.y+scaled(l.b.y-l.a.y,num,den),wrap(l.a.x+scaled(wrap(l.b.x-l.a.x),num,den))};return PathStatus::Ok;
    }
};
}
