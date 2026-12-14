// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include <memory>
#ifdef ARDUINO_ARCH_ESP32
#include <esp_rom_crc.h>
#endif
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
#ifdef ARDUINO_ARCH_ESP32
    return esp_rom_crc32_le(0,p,n);
#else
    constexpr uint32_t tab[]={0,0x1db71064,0x3b6e20c8,0x26d930ac,0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,
        0xedb88320,0xf00f9344,0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c};
    uint32_t u=~0u;while(n--){u^=*p++;u=(u>>4)^tab[u&15];u=(u>>4)^tab[u&15];}return ~u;
#endif
}
struct MapFree {void operator()(void* p)const{free(p);}};
template<class T> using MapBuf=std::unique_ptr<T,MapFree>;
struct ElevGrid {
    static constexpr int Side=12288,Max=129*129;
    MapBuf<uint8_t> in,raw,tones;MapBuf<int16_t> z;int n=0,x=0,y=0,cell=0;const void* cached=nullptr;uint32_t edition=0;float eastFactor=1,slope=0;
    bool alloc(){if(!in)in.reset((uint8_t*)ps_malloc(40000));if(!raw)raw.reset((uint8_t*)ps_malloc(2*Max));
        if(!z)z.reset((int16_t*)ps_malloc(2*Max));
        if(!tones)tones.reset((uint8_t*)ps_malloc(Max));
        if(in && raw && z && tones)return true;
        // A failed tile allocation must release its share of the renderer and logger budget.
        in.reset();raw.reset();z.reset();tones.reset();cached=nullptr;return false;}
    int height(int i,int j)const{return z.get()[j*(n+1)+i];} // in four-metre units; INT16_MIN = no data
    int tone(int i,int j){
        unsigned at=j*n+i;auto& v=tones.get()[at];if(v)return v-1;
        int a=height(i,j),b=height(i+1,j),c=height(i+1,j+1),d=height(i,j+1);int t=0;
        if(std::min({a,b,c,d})!=INT16_MIN){float e=(b+c-a-d)*slope*eastFactor,s=(a+b-c-d)*slope,sl=e*e+s*s;
            float light=(.7071f+.5f*e+.5f*s)/sqrtf(1+sl);t=std::max((light<.64f)+(light<.48f)+(light<.25f),(sl>.27f*.27f)+(sl>.72f*.72f));}
        v=t+1;return t;
    }
    bool tile(const MapBytes& file,uint32_t at,unsigned size,uint32_t crc,unsigned cells,int tx,int ty,const void* key,uint32_t version,float east,int constant=0){
        if(cached==key && edition==version && n==int(cells) && x==tx*Side && y==ty*Side)return true;
        if(!alloc())return false;
        unsigned m=(cells+1)*(cells+1);
        if(size){if(size>40000 || !file.get(at,in.get(),size) || mapCrc(in.get(),size)!=crc ||
            tinfl_decompress_mem_to_mem(raw.get(),2*m,in.get(),size,TINFL_FLAG_PARSE_ZLIB_HEADER)!=2*m)return false;
            cached=nullptr;for(unsigned j=0,k=0;j<=cells;++j){uint16_t prev=0;for(unsigned i=0;i<=cells;++i,++k){
                unsigned v=raw.get()[k]+256u*raw.get()[m+k];prev+=uint16_t((v>>1)^-int(v&1));int16_t h=int16_t(prev);
                if(h!=INT16_MIN && (h< -3000 || h>2400))return false;
                z.get()[k]=h;}}
        }else std::fill_n(z.get(),m,int16_t(constant));
        memset(tones.get(),0,cells*cells);n=cells;cell=Side/n;slope=2.f/cell;x=tx*Side;y=ty*Side;eastFactor=east;edition=version;cached=key;return true;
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
        return g.tile(file,val<uint32_t>(r+8),val<uint32_t>(r+12),val<uint32_t>(r+16),r[4],x,y,r,0,1);
    }
};
// The SD index is rectangular and paged. Pan cost depends on visible tiles, even on a continent-size file.
class EuropeElevation {
    MapBytes file{};uint32_t base=0,tag=0,page=UINT32_MAX;int x0=0,y0=0,nx=0,ny=0,cells=0,zoom=0;
    alignas(4) uint8_t index[512]{};
public:
    bool active()const{return file.src;}
    void bounds(float& w,float& s,float& e,float& n)const{w=x0*ElevGrid::Side;s=y0*ElevGrid::Side;e=(x0+nx)*ElevGrid::Side-1;n=(y0+ny)*ElevGrid::Side-1;}
    uint32_t payloadOffset()const{return base;}
    bool matches(int x,int y,int e,int n,int grid,int z)const{return active() && x0==x && y0==y && x0+nx==e && y0+ny==n && cells==grid && zoom==z;}
    void remove(){file={};page=UINT32_MAX;}
    bool open(MapBytes f,const uint8_t* source=nullptr){
        remove();auto b=index;if(f.len<1024 || f.len>(1u<<30) || !f.get(0,b,512) || memcmp(b,"EGD1",4) || val<uint16_t>(b+4)!=1 || val<uint16_t>(b+6)!=ElevGrid::Side ||
            mapCrc(b,508)!=val<uint32_t>(b+508) || val<uint32_t>(b+20)!=f.len || val<uint32_t>(b+28)!=0x43484731 || (source && memcmp(source,b+32,32)))return false;
        x0=val<int16_t>(b+8);y0=val<int16_t>(b+10);nx=val<uint16_t>(b+12);ny=val<uint16_t>(b+14);cells=b[16];zoom=b[17];base=val<uint32_t>(b+24);tag=val<uint32_t>(b+508);
        if(!nx || !ny || int64_t(nx)*ny>1000000 || x0< -1500 || x0+nx>1500 || y0< -1500 || y0+ny>1500 ||
           (cells!=16 && cells!=32 && cells!=64 && cells!=128) || b[17]>12 || val<uint16_t>(b+18) || base!=512u*(1+(nx*ny+40)/41) || base>f.len)return false;
        file=f;return true;
    }
    bool load(int x,int y,ElevGrid& g){
        if(!active() || x<x0 || x>=x0+nx || y<y0 || y>=y0+ny)return false;
        if(g.cached==this && g.edition==tag && g.x==x*ElevGrid::Side && g.y==y*ElevGrid::Side)return true;
        unsigned id=(y-y0)*nx+(x-x0),p=id/41;
        if(page!=p){page=UINT32_MAX;if(!file.get(512*(p+1),index,512) || memcmp(index,"EGI1",4) || val<uint32_t>(index+4)!=p ||
            val<uint32_t>(index+8)!=tag || mapCrc(index,508)!=val<uint32_t>(index+508))return false;
            page=p;}
        auto r=index+12+12*(id%41);auto off=val<uint32_t>(r),crc=val<uint32_t>(r+4);unsigned size=val<uint16_t>(r+8);int v=val<int16_t>(r+10);
        if(size?(off<base || off>file.len || size>file.len-off || v!=0):(off || crc || v< -3000 || v>2400))return false;
        float lat=47.1f+(y+.5f)*ElevGrid::Side/111132.f;float east=.68072087f/std::max(.08f,cosf(lat*.01745329252f));
        return g.tile(file,off,size,crc,cells,x,y,this,tag,east,v);
    }
};
class RegionalRelief;
struct Terrain {
    RegionalRelief* regional=nullptr;bool (*regionHeight)(Terrain&,int,int)=nullptr;
    ElevBank core,detail;EuropeElevation europe;ElevGrid grid;
    bool (*openEurope)(Terrain&)=nullptr;
    bool load(int x,int y){return detail.load(x,y,grid) || (regional && regionHeight && regionHeight(*this,x,y)) || core.load(x,y,grid) ||
        ((europe.active() || (openEurope && openEurope(*this))) && europe.load(x,y,grid));}
};
}
