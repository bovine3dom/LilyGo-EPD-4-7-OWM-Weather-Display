// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include <memory>
namespace badge {
struct MapBytes {
    const void* src=nullptr;size_t len=0;bool (*reader)(const void*,size_t,void*,size_t)=nullptr;
    bool get(size_t at,void* out,size_t n)const{
        if(!src || at>len || n>len-at)return false;
        if(reader)return reader(src,at,out,n);
        memcpy(out,static_cast<const uint8_t*>(src)+at,n);return true;
    }
};
inline uint32_t mapCrc(const uint8_t* p,size_t n){
    constexpr uint32_t tab[]={0,0x1db71064,0x3b6e20c8,0x26d930ac,0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,
        0xedb88320,0xf00f9344,0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c};
    uint32_t u=~0u;while(n--){u^=*p++;u=(u>>4)^tab[u&15];u=(u>>4)^tab[u&15];}return ~u;
}
struct MapFree {void operator()(void* p)const{free(p);}};
template<class T> using MapBuf=std::unique_ptr<T,MapFree>;
struct ElevGrid {
    static constexpr int Side=12288,Max=129*129;
    MapBuf<uint8_t> in,raw,tones;MapBuf<int16_t> z;int n=0,x=0,y=0,cell=0;const void* cached=nullptr;
    bool alloc(){if(!in)in.reset((uint8_t*)ps_malloc(40000));if(!raw)raw.reset((uint8_t*)ps_malloc(2*Max));
        if(!z)z.reset((int16_t*)ps_malloc(2*Max));
        if(!tones)tones.reset((uint8_t*)ps_malloc(Max));
        return in && raw && z && tones;}
    int height(int i,int j)const{return z.get()[j*(n+1)+i];} // in four-metre units; INT16_MIN = no data
    int tone(int i,int j){
        unsigned at=j*n+i;auto& v=tones.get()[at];if(v)return v-1;
        int a=height(i,j),b=height(i+1,j),c=height(i+1,j+1),d=height(i,j+1);int t=0;
        if(std::min({a,b,c,d})!=INT16_MIN){float e=(b+c-a-d)*(2.f/cell),s=(a+b-c-d)*(2.f/cell),sl=e*e+s*s;
            float light=(.7071f+.5f*e+.5f*s)/sqrtf(1+sl);t=std::max((light<.64f)+(light<.48f)+(light<.25f),(sl>.27f*.27f)+(sl>.72f*.72f));}
        v=t+1;return t;
    }
};
class ElevBank {
    MapBytes file;MapBuf<uint8_t> index;unsigned count_=0;
    const uint8_t* row(unsigned i)const{return index.get()+20*i;}
public:
    unsigned count()const{return count_;}
    bool open(MapBytes f){
        count_=0;index.reset();uint8_t h[32];if(!f.get(0,h,32) || memcmp(h,"ELV1",4) || val<uint16_t>(h+4)!=1 || val<uint16_t>(h+6)!=ElevGrid::Side || val<uint32_t>(h+24)!=0x43484731 || val<uint32_t>(h+28))return false;
        unsigned n=val<uint32_t>(h+8),total=val<uint32_t>(h+12);if(!n || n>2500 || total>f.len || total<32+20*n)return false;
        index.reset((uint8_t*)ps_malloc(20*n));if(!index || !f.get(32,index.get(),20*n) || mapCrc(index.get(),20*n)!=val<uint32_t>(h+16))return false;
        unsigned off=32+20*n;int px=-1001,py=-1001;
        for(unsigned i=0;i<n;++i){auto r=row(i);int x=val<int16_t>(r),y=val<int16_t>(r+2);unsigned sz=val<uint32_t>(r+12);
            if(x< -1000 || x>1000 || y< -1000 || y>1000 || x<px || (x==px && y<=py) || (r[4]!=32 && r[4]!=64 && r[4]!=128) || r[5]!=4 || val<uint16_t>(r+6) || val<uint32_t>(r+8)!=off || !sz || sz>40000 || sz>total-off)return false;
            off+=sz;px=x;py=y;}
        if(off!=total)return false;
        file=f;count_=n;return true;
    }
    bool load(int x,int y,ElevGrid& g)const{
        unsigned l=0,h=count_;while(l<h){unsigned m=(l+h)/2;auto r=row(m);int a=val<int16_t>(r),b=val<int16_t>(r+2);if(a<x || (a==x && b<y))l=m+1;else h=m;}
        if(l==count_)return false;
        auto r=row(l);if(val<int16_t>(r)!=x || val<int16_t>(r+2)!=y)return false;
        if(g.cached==r)return true;
        if(!g.alloc())return false;
        unsigned size=val<uint32_t>(r+12),n=r[4],m=(n+1)*(n+1);
        if(!file.get(val<uint32_t>(r+8),g.in.get(),size) || mapCrc(g.in.get(),size)!=val<uint32_t>(r+16) || tinfl_decompress_mem_to_mem(g.raw.get(),2*m,g.in.get(),size,TINFL_FLAG_PARSE_ZLIB_HEADER)!=2*m)return false;
        g.cached=nullptr;for(unsigned j=0,k=0;j<=n;++j){uint16_t prev=0;for(unsigned i=0;i<=n;++i,++k){unsigned v=g.raw.get()[k]+256u*g.raw.get()[m+k];prev+=uint16_t((v>>1)^-int(v&1));int16_t z=int16_t(prev);
                if(z!=INT16_MIN && (z< -300 || z>2400))return false;
                g.z.get()[k]=z;}}
        memset(g.tones.get(),0,n*n);g.x=x*ElevGrid::Side;g.y=y*ElevGrid::Side;g.n=n;g.cell=ElevGrid::Side/n;g.cached=r;return true;
    }
};
struct Terrain {
    ElevBank core,detail;ElevGrid grid;
    bool load(int x,int y){return detail.load(x,y,grid) || core.load(x,y,grid);}
};
}
