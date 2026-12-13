// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include <memory>

namespace badge {
// CHM1. Node identity comes from OSM references, including at a grade-separated crossing.
// Each 1 km tile owns a contiguous range of nodes. Every segment is shorter than 384 m.
class SwissGraph {
    template<class T> struct Drop {void operator()(T* p)const{free(p);}};
    template<class T> using Ptr=std::unique_ptr<T,Drop<T>>;
    template<class T> static Ptr<T> array(size_t n){return Ptr<T>(static_cast<T*>(ps_calloc(n,sizeof(T))));}
    static Ptr<uint8_t> inflate(const uint8_t* src,size_t size,size_t cap,size_t& n){
        if(size<5)return {};
        n=val<uint32_t>(src);if(!n || n>cap)return {};
        Ptr<uint8_t> data(static_cast<uint8_t*>(ps_malloc(n)));
        if(!data || tinfl_decompress_mem_to_mem(data.get(),n,src+4,size-4,TINFL_FLAG_PARSE_ZLIB_HEADER)!=n)return {};
        return data;
    }
    struct Tile {int16_t x,y;uint32_t first;};
    struct Node {int32_t x,y;};
    struct Link {uint32_t a,bf;};
    Ptr<Tile> tiles;Ptr<Node> nodes;Ptr<Link> links;Ptr<uint32_t> offsets,adj;
    Ptr<uint8_t> names,relief,water;unsigned nt=0,nv=0,ne=0,nn=0;
    // The full Swiss overview must leave room for the card reader on
    // every route. Its immutable source stays mapped in application flash.
    static constexpr unsigned Shade=128,Block=Shade*Shade/4,Slots=8;
    const uint8_t* shadeIndex=nullptr;
    const uint8_t* shadeData=nullptr;
    mutable unsigned cached[Slots]{},next=0,last=0;
    const uint8_t* shade(unsigned id)const{
        if(cached[last]==id+1)return relief.get()+last*Block;
        auto at=val<uint32_t>(shadeIndex+4*id),end=val<uint32_t>(shadeIndex+4*id+4);
        if(at==end)return nullptr;
        for(unsigned j=0;j<Slots;++j)if(cached[j]==id+1){
            last=j;return relief.get()+j*Block;
        }
        auto p=relief.get()+next*Block;
        cached[next]=0;
        if(tinfl_decompress_mem_to_mem(p,Block,shadeData+at,end-at,TINFL_FLAG_PARSE_ZLIB_HEADER)!=Block)return nullptr;
        cached[next]=id+1;last=next;next=(next+1)%Slots;
        return p;
    }
    static bool delta(const uint8_t*& p,const uint8_t* end,int& value){
        unsigned n=0;for(int shift=0;shift<=14 && p!=end;shift+=7){unsigned b=*p++;n|=(b&127)<<shift;
            if(!(b&128)){value=n&1?-1-int(n/2):int(n/2);return true;}}
        return false;
    }
    int32_t x0=0,y0=0;unsigned w=0,h=0,step=0;bool ok=false;
    static constexpr int Side=1024,Reach=384;
    static int cell(float x){return int(floorf(x/Side));}
    template<class F> void visit(float x0,float y0,float x1,float y1,F f)const{
        int xlo=cell(x0),xhi=cell(x1),ylo=cell(y0),yhi=cell(y1);
        for(int x=xlo;x<=xhi;++x){
            unsigned l=0,r=nt;
            while(l<r){unsigned m=(l+r)/2;const auto& t=tiles.get()[m];
                if(t.x<x || (t.x==x && t.y<ylo))l=m+1;else r=m;}
            for(;l<nt;++l){const auto& t=tiles.get()[l];if(t.x!=x || t.y>yhi)break;
                for(unsigned i=t.first;i<tiles.get()[l+1].first;++i){const auto& p=nodes.get()[i];
                    if(p.x>=x0 && p.x<=x1 && p.y>=y0 && p.y<=y1)f(i);}}
        }
    }
public:
    bool ready()const{return ok;}
    unsigned nodeCount()const{return nv;}unsigned edgeCount()const{return ne;}
    unsigned cellSize()const{return step;}
    bool begin(const uint8_t* src,size_t size){
        ok=false;if(size<32 || memcmp(src,"CHM1",4))return false;
        nt=val<uint32_t>(src+4);nv=val<uint32_t>(src+8);ne=val<uint32_t>(src+12);nn=val<uint32_t>(src+16);
        size_t g=val<uint32_t>(src+20),n=val<uint32_t>(src+24),s=val<uint32_t>(src+28);
        if(!nt || !nv || !ne || nt>30000 || nv>200000 || ne>240000 || nn>30000 ||
           g>size-32 || n>size-32-g || s!=size-32-g-n)return false;
        size_t len=0;auto bytes=inflate(src+32,g,3000000,len);if(!bytes)return false;
        tiles=array<Tile>(nt+1);nodes=array<Node>(nv);links=array<Link>(ne);offsets=array<uint32_t>(nv+1);
        if(!tiles || !nodes || !links || !offsets)return false;
        const uint8_t *p=bytes.get(),*end=p+len;unsigned i=0,k=0;
        for(unsigned t=0;t<nt;++t){
            if(end-p<6)return false;
            Tile tile{val<int16_t>(p),val<int16_t>(p+2),i};unsigned count=val<uint16_t>(p+4);p+=6;
            if(!count || count>nv-i)return false;
            if(t){const auto& last=tiles.get()[t-1];if(tile.x<last.x || (tile.x==last.x && tile.y<=last.y))return false;}
            tiles.get()[t]=tile;
            for(unsigned j=0;j<count;++j,++i){
                if(end-p<5)return false;
                unsigned x=val<uint16_t>(p),y=val<uint16_t>(p+2),deg=p[4];p+=5;
                if(x>=Side || y>=Side || deg>ne-k)return false;
                nodes.get()[i]={tile.x*Side+int(x),tile.y*Side+int(y)};
                for(unsigned d=0;d<deg;++d){
                    unsigned code=0,shift=0;
                    for(;;){if(p==end || shift>21)return false;unsigned b=*p++;code|=(b&127)<<shift;if(!(b&128))break;shift+=7;}
                    unsigned diff=code>>4;if(!diff || diff>=nv-i)return false;
                    unsigned b=i+diff;links.get()[k++]={i,(b<<4)|(code&15)};
                    ++offsets.get()[i+1];++offsets.get()[b+1];
                }
            }
        }
        if(p!=end || i!=nv || k!=ne)return false;
        tiles.get()[nt]={0,0,nv};bytes.reset();
        for(unsigned j=1;j<=nv;++j)offsets.get()[j]+=offsets.get()[j-1];
        adj=array<uint32_t>(2*ne);auto fill=array<uint32_t>(nv);if(!adj || !fill)return false;
        memcpy(fill.get(),offsets.get(),nv*4);
        for(unsigned j=0;j<ne;++j){auto e=edge(j);adj.get()[fill.get()[e.a]++]=j;adj.get()[fill.get()[e.b]++]=j;}
        fill.reset();names=inflate(src+32+g,n,1200000,len);if(!names)return false;
        p=names.get();end=p+len;
        for(unsigned j=0;j<nn;++j){if(end-p<12 || p[8]>2 || !p[10] || p[10]>38 || end-p<12+p[10])return false;p+=12+p[10];}
        if(p!=end)return false;
        w=h=step=0;shadeIndex=shadeData=nullptr;
        if(s>=24 && !memcmp(src+32+g+n,"SHD1",4)){
            p=src+32+g+n;
            x0=val<int32_t>(p+4);y0=val<int32_t>(p+8);w=val<uint32_t>(p+12);h=val<uint32_t>(p+16);step=val<uint16_t>(p+20);
            if(!w || w%4 || !h || w>8192 || h>8192 || step<64 || step>1024 || val<uint16_t>(p+22)!=Shade)return false;
            unsigned count=((w+Shade-1)/Shade)*((h+Shade-1)/Shade);
            unsigned head=24+4*(count+1);
            if(head>s || val<uint32_t>(p+24) || val<uint32_t>(p+head-4)!=s-head)return false;
            for(unsigned i=0;i<count;++i)
                if(val<uint32_t>(p+24+4*i)>val<uint32_t>(p+28+4*i))return false;
            relief=array<uint8_t>(Slots*Block);if(!relief)return false;
            shadeIndex=p+24;shadeData=p+head;
            next=last=0;std::fill_n(cached,Slots,0u);
        }else if(s){
            relief=inflate(src+32+g+n,s,2500000,len);if(!relief || len<20)return false;p=relief.get();
            x0=val<int32_t>(p);y0=val<int32_t>(p+4);w=val<uint32_t>(p+8);h=val<uint32_t>(p+12);step=val<uint16_t>(p+16);
            if(!w || w%4 || !h || w>8192 || h>8192 || step<64 || step>1024 || len!=20+w/4*h)return false;
        }
        return ok=true;
    }
    field::V node(int i)const{const auto& p=nodes.get()[i];return {float(p.x),float(p.y)};}
    field::Edge edge(int i)const{const auto& e=links.get()[i];return {int(e.a),int(e.bf>>4),uint8_t(e.bf&15)};}
    bool onRoute(int)const{return false;} // A national network alone supplies no itinerary at a switch.
    template<class F> void incident(unsigned i,F f)const{
        for(auto j=offsets.get()[i];j<offsets.get()[i+1];++j)f(adj.get()[j]);
    }
    template<class F> void window(float x0,float y0,float x1,float y1,F f)const{
        x0-=Reach;y0-=Reach;x1+=Reach;y1+=Reach;
        visit(x0,y0,x1,y1,[&](unsigned i){incident(i,[&](int id){
            auto e=edge(id);if(e.a!=int(i)){auto a=node(e.a);if(a.x>=x0 && a.x<=x1 && a.y>=y0 && a.y<=y1)return;}
            f(id);
        });});
    }
    template<class F> void nearby(field::V p,float r,F f)const{window(p.x-r,p.y-r,p.x+r,p.y+r,f);}
    template<class F> void labels(F f)const{
        auto p=names.get();for(unsigned i=0;i<nn;++i){f(field::V{float(val<int32_t>(p)),float(val<int32_t>(p+4))},p[8],p[9],p+12,p[10]);p+=12+p[10];}
    }
    bool beginScenery(const uint8_t* src,size_t size){
        water.reset();size_t len=0;auto bytes=inflate(src,size,800000,len);
        if(!bytes || len<12 || memcmp(bytes.get(),"LNS1",4) || val<uint32_t>(bytes.get()+8)!=len-12)return false;
        auto p=static_cast<const uint8_t*>(bytes.get()+12),end=p+len-12;unsigned count=val<uint32_t>(p-8);
        if(!count || count>(len-12)/20)return false;
        for(unsigned i=0;i<count;++i){
            if(end-p<16)return false;
            int x=val<int32_t>(p),y=val<int32_t>(p+4),w=val<uint16_t>(p+8),h=val<uint16_t>(p+10);
            unsigned n=val<uint16_t>(p+12),points=p[14],kind=p[15];p+=16;
            if(x< -250000 || x>250000 || y< -250000 || y>250000 || kind>3 || points<2 || points>48 || n>size_t(end-p))return false;
            auto stop=p+n;int u=0,v=0;
            for(unsigned j=0;j<points;++j){int a,b;if(!delta(p,stop,a) || !delta(p,stop,b))return false;
                u+=a;v+=b;if(u<0 || u>w || v<0 || v>h)return false;}
            if(p!=stop)return false;
        }
        if(p!=end)return false;
        water=std::move(bytes);return true;
    }
    template<class F> void sceneryLines(float left,float bottom,float right,float top,bool largeOnly,F draw)const{
        if(!water)return;
        auto p=static_cast<const uint8_t*>(water.get()+12);
        for(unsigned i=val<uint32_t>(p-8);i;--i){
            int x=val<int32_t>(p),y=val<int32_t>(p+4);unsigned n=val<uint16_t>(p+12),points=p[14],kind=p[15];
            auto q=p+16,end=q+n;
            bool inside=4*x<=right && 4*y<=top && 4*(x+val<uint16_t>(p+8))>=left && 4*(y+val<uint16_t>(p+10))>=bottom;
            if(inside && (!largeOnly || kind==2)){
                for(unsigned j=0;j<points;++j){int a,b;if(!delta(q,end,a) || !delta(q,end,b))return;
                    if(j)draw(field::V{float(x*4),float(y*4)},field::V{float((x+a)*4),float((y+b)*4)},kind);
                    x+=a;y+=b;}
            }
            p=end;
        }
    }
    int tone(float x,float y)const{
        if(!step || x<x0 || y<y0)return 0;
        unsigned col=unsigned(x-x0)/step,row=unsigned(y-y0)/step;if(col>=w || row>=h)return 0;
        if(shadeIndex){
            auto tile=shade((row/Shade)*((w+Shade-1)/Shade)+col/Shade);
            return tile?(tile[((row%Shade)*Shade+col%Shade)/4]>>(6-2*(col%4)))&3:0;
        }
        return (relief.get()[20+(row*w+col)/4]>>(6-2*(col%4)))&3;
    }
};
}
