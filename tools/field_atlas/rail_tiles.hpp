// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_geometry.hpp"
#include "../ridebook/station_card.hpp"
#include <cstring>
namespace field::tiles {
using ridebook::sd::le32;using ridebook::sd::le16;using ridebook::sd::crc32;
enum class Result {Ok,Outside,TooWide,Invalid};
class RailTiles {
    enum Table:unsigned {Tiles,Links,Masks};struct Tab{uint32_t start,n;uint16_t size,cap;};
    struct Cache{alignas(4) uint8_t data[4096];uint32_t pg=UINT32_MAX;};Cache index{},geometry{};Tab tabs[3]{};Box bounds{};
    static constexpr unsigned Fences=96;
    uint32_t fence[2][Fences]{};bool active=false,indexed=false;uint32_t seed=0;
    template<class Read> const uint8_t* row(Read& rd,Table t,uint32_t i){
        const auto& a=tabs[t];if(!active||i>=a.n)return nullptr;auto& c=t==Links?geometry:index;
        auto n=i/a.cap,pg=a.start+n;if(c.pg!=pg){c.pg=UINT32_MAX;++reads;
            if(!rd(pg,c.data)||std::memcmp(c.data,"RLP1",4)||le32(c.data+4)!=pg||le16(c.data+8)!=t ||
               le16(c.data+10)!=std::min<uint32_t>(a.cap,a.n-n*a.cap)||crc32(c.data,4092,seed)!=le32(c.data+4092))return nullptr;
            c.pg=pg;
        }
        return c.data+12+i%a.cap*a.size;
    }
    template<class Read,class F> bool visit(Read& rd,Table table,Box b,int lv,F f){
        int scale=lv<0?1:factor(unsigned(lv)),x0=tx(b.w)/scale,x1=tx(b.e)/scale;
        uint32_t base=lv<0?0:unsigned(lv)*KeyStride;
        const auto &a=tabs[table];uint32_t cursor=0,np=(uint64_t(a.n)+a.cap-1)/a.cap,stride=std::max(1u,(np+Fences-1)/Fences);
        unsigned groups=(np+stride-1)/stride;const auto* fences=fence[table==Masks];
        for(int y=ty(b.s)/scale;y<=ty(b.n)/scale;++y){uint32_t start=base+key(x0,y),end=base+key(x1,y),lo=cursor,hi=a.n;
            if(indexed){auto group=unsigned(std::lower_bound(fences,fences+groups,start)-fences);if(group==groups)break;
                lo=std::max(lo,uint32_t(uint64_t(group)*stride*a.cap));
                hi=uint32_t(std::min<uint64_t>(hi,uint64_t(group+1)*stride*a.cap));}
            // Most adjacent rows share a directory page. Use its key range before a card seek.
            if(lo<hi && index.pg>=a.start && index.pg-a.start<np){
                uint32_t from=(index.pg-a.start)*a.cap,until=from+le16(index.data+10);
                if(from<hi && until>lo){
                    if(le32(index.data+12)>start)hi=std::min(hi,from);
                    else if(le32(index.data+12+(until-from-1)*a.size)<start)lo=std::max(lo,until);
                    else{lo=std::max(lo,from);hi=std::min(hi,until);}
                }}
            while(lo<hi){auto mid=lo+(hi-lo)/2;auto p=row(rd,table,mid);if(!p)return false;if(le32(p)<start)lo=mid+1;else hi=mid;}
            uint32_t last=0;
            for(;lo<tabs[table].n;++lo){auto p=row(rd,table,lo);if(!p)return false;auto k=le32(p);if(k>end)break;
                if(k<start || (last&&k<=last) || !f(k-base,p))return false;
                last=k;
            }cursor=lo;
        }return true;
    }
    Result region(Box& b,int scale){clipped=false;examined=0;if(!active||!valid(b))return Result::Invalid;
        auto old=b;b={std::max(b.w,bounds.w),std::max(b.s,bounds.s),std::min(b.e,bounds.e),std::min(b.n,bounds.n)};
        if(b.w>b.e||b.s>b.n)return Result::Outside;
        clipped=old.w!=b.w||old.e!=b.e||old.s!=b.s||old.n!=b.n;
        return int64_t(tx(b.e)/scale-tx(b.w)/scale+1)*(ty(b.n)/scale-ty(b.s)/scale+1)>4096?Result::TooWide:Result::Ok;
    }
  public:
    uint32_t reads=0,examined=0;bool clipped=false;
    Box extent()const{return bounds;}
    void remove(){active=false;index.pg=geometry.pg=UINT32_MAX;}
    // A checked card edition identifies the whole object. Standalone callers can additionally pin the source PBF.
    template<class Read> bool open(Read& rd,uint64_t bytes,const uint8_t* source=nullptr){
        remove();reads=1;auto p=index.data;
        if(bytes>1ull<<30||!rd(0,p)||std::memcmp(p,"RLT1",4)||le16(p+4)!=1||le16(p+6)!=3||(source && std::memcmp(source,p+8,32))||
           (seed=crc32(p,4092))!=le32(p+4092)||le32(p+56)!=Step||le32(p+60)!=Levels)return false;
        bounds={int32_t(le32(p+40)),int32_t(le32(p+44)),int32_t(le32(p+48)),int32_t(le32(p+52))};if(!valid(bounds)||bounds.w==bounds.e||bounds.s==bounds.n)return false;
        unsigned width[]={12,24,132};uint64_t next=1;
        for(unsigned i=0;i<3;++i){auto q=p+64+i*12;auto& a=tabs[i];a={le32(q),le32(q+4),le16(q+8),le16(q+10)};
            if(a.start!=next||a.size!=width[i]||a.cap!=4080/a.size)return false;
            next+=(uint64_t(a.n)+a.cap-1)/a.cap;}
        indexed=std::memcmp(p+164,"RFI1",4)==0;
        if(!indexed && le32(p+164))return false;
        if(indexed)for(unsigned j=0;j<2;++j){
            const auto &a=tabs[j?Masks:Tiles];uint32_t np=(uint64_t(a.n)+a.cap-1)/a.cap,stride=std::max(1u,(np+Fences-1)/Fences);
            unsigned groups=(np+stride-1)/stride;
            for(unsigned i=0;i<groups;++i){auto k=le32(p+168+4*(j*Fences+i));if(i && k<=fence[j][i-1])return false;fence[j][i]=k;}
        }
        return active=next*4096==bytes;
    }
    // Visit each source edge+flag combination once per viewport. Discard the frame if a read fails.
    template<class Read,class F> Result detail(Read& rd,Box b,unsigned maxRows,F f){
        auto r=region(b,1);if(r!=Result::Ok)return r;uint64_t needed=0;
        if(maxRows<tabs[Links].n && !visit(rd,Tiles,b,-1,[&](uint32_t,const uint8_t* p){auto i=le32(p+4),n=le32(p+8);needed+=n;
            return n && i<=tabs[Links].n && n<=tabs[Links].n-i;}))return Result::Invalid;
        if(needed>maxRows)return Result::TooWide;
        bool ok=visit(rd,Tiles,b,-1,[&](uint32_t k,const uint8_t* ix){auto first=le32(ix+4),n=le32(ix+8);Box t=tile(k%Cols,k/Cols);
            if(!n || first>tabs[Links].n || n>tabs[Links].n-first)return false;
            for(uint32_t i=0;i<n;++i){auto p=row(rd,Links,first+i);Edge e{};if(!p||!decode(p,t,e))return false;++examined;
                Slice s;if(cut(b,e,s)&&owner(e,s,b)==k)f(e);
            }return true;});return ok?Result::Ok:Result::Invalid;
    }
    // Each callback receives a 32 x 32 bit mask, south row first, west in bit zero. Consume it before the callback returns.
    template<class Read,class F> Result overview(Read& rd,Box b,unsigned lv,unsigned maxMasks,F f){
        if(lv>=Levels)return Result::Invalid;
        int scale=factor(lv);auto r=region(b,scale);if(r!=Result::Ok)return r;unsigned n=0;
        unsigned cells=unsigned(tx(b.e)/scale-tx(b.w)/scale+1)*unsigned(ty(b.n)/scale-ty(b.s)/scale+1);
        if(cells>maxMasks && !visit(rd,Masks,b,int(lv),[&](uint32_t,const uint8_t*){++n;return true;}))return Result::Invalid;
        if(n>maxMasks)return Result::TooWide;
        return visit(rd,Masks,b,int(lv),[&](uint32_t k,const uint8_t* p){++examined;f(tile(k%Cols,k/Cols,scale),p+4);return true;})?Result::Ok:Result::Invalid;
    }
    // Choose a level for a redraw. With a fixed camera, marker updates can reuse the rendered basemap.
    template<class Read,class Line,class Mask> Result viewport(Read& rd,Box b,unsigned width,unsigned height,
                                    unsigned maxRows,unsigned maxMasks,int &level,Line line,Mask mask){
        level=-1;if(!valid(b)||!width||!height)return Result::Invalid;
        unsigned foot=std::min(unsigned(b.e-b.w)/width,unsigned(b.n-b.s)/height);
        for(unsigned lv=0;lv<Levels;++lv)if(unsigned(Step*factor(lv)/32)<=foot)level=int(lv);
        if(level<0){auto r=detail(rd,b,maxRows,line);if(r!=Result::TooWide)return r;level=0;}
        for(;level<int(Levels);++level){auto r=overview(rd,b,unsigned(level),maxMasks,mask);if(r!=Result::TooWide)return r;}
        return Result::TooWide;
    }
};
}
