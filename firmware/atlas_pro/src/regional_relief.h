// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "elevation.h"
namespace badge {
// A single 4 KiB catalogue selects four independently seekable files per region.
class RegionalRelief {
    enum { Side=12288, Region=96, Shade=4096, N=128, Slot=6144, MaxBlocks=32 };
    struct Block {uint32_t off,crc;unsigned size;int value;};
    struct PageFile {
        MapBytes f{};uint32_t base=0,tag=0,p=UINT32_MAX;int x=0,y=0,nx=0,ny=0;
        alignas(4) uint8_t idx[512]{};
        bool open(MapBytes src,const uint8_t* r,unsigned type,unsigned zoom){
            f={};p=UINT32_MAX;unsigned k=type==1?3:1;
            x=val<int16_t>(r)*int(k);y=val<int16_t>(r+2)*int(k);nx=val<int16_t>(r+4)*int(k)-x;ny=val<int16_t>(r+6)*int(k)-y;
            base=512u*(1+(nx*ny+40)/41);
            if(!src.get(0,idx,512) || memcmp(idx,type==1?"ESD1":"ECD1",4) || val<uint16_t>(idx+4)!=1 || val<uint16_t>(idx+6)!=Side/k ||
               val<int16_t>(idx+8)!=x || val<int16_t>(idx+10)!=y || val<uint16_t>(idx+12)!=nx || val<uint16_t>(idx+14)!=ny || idx[16]!=N || idx[17]!=zoom ||
               val<uint16_t>(idx+18)!=(type==1?0:type==2?12:48) || val<uint32_t>(idx+20)!=src.len || val<uint32_t>(idx+24)!=base || base>src.len ||
               val<uint32_t>(idx+28)!=0x43484731 || memcmp(idx+32,r+8,32) || (tag=val<uint32_t>(idx+508))!=mapCrc(idx,508))return false;
            f=src;return true;
        }
        bool entry(int a,int b,bool shade,Block& row){
            if(!f.src || a<x || a>=x+nx || b<y || b>=y+ny)return false;
            unsigned id=(b-y)*nx+a-x,q=id/41;
            if(q!=p){p=UINT32_MAX;
                if(!f.get(512*(1+q),idx,512) || memcmp(idx,shade?"ESI1":"ECI1",4) || val<uint32_t>(idx+4)!=q ||
                val<uint32_t>(idx+8)!=tag || mapCrc(idx,508)!=val<uint32_t>(idx+508))return false;
                p=q;}
            auto s=idx+12+12*(id%41);row={val<uint32_t>(s),val<uint32_t>(s+4),val<uint16_t>(s+8),val<int16_t>(s+10)};
            return row.size?(row.off>=base && row.off<=f.len && row.size<=f.len-row.off):!row.off && !row.crc;
        }
    };
    using Open=bool (*)(void*,unsigned,const uint8_t*,unsigned,MapBytes&);
    MapBuf<uint8_t> cat,slots[MaxBlocks],packed,raw;size_t packCap=0,rawCap=0;void* ctx=nullptr;Open acquire=nullptr;
    int x0=0,y0=0,nx=0,ny=0,cols=0,zoom=0,active[4]{};EuropeElevation heights;PageFile files[3];
    int wx=0,wy=0,wn=0,wh=0;int8_t flags[MaxBlocks]{};
    int index(int a,int b){int x=a-x0,y=b-y0;return unsigned(x)>=unsigned(nx) || unsigned(y)>=unsigned(ny)?-1:y/Region*cols+x/Region;}
    static int floor3(int x){return x>=0?x/3:(x-2)/3;}
    bool select(unsigned type,int i){
        if(!ctx || i<0)return false;
        if(active[type]==i)return true;
        auto r=cat.get()+64+184*i;auto obj=r+40+36*type;MapBytes f;active[type]=-1;
        if(!acquire(ctx,type,obj+4,val<uint32_t>(obj),f) || f.len!=val<uint32_t>(obj))return false;
        if(type==0){if(!heights.open(f,r+8) || !heights.matches(val<int16_t>(r),val<int16_t>(r+2),val<int16_t>(r+4),val<int16_t>(r+6),N,zoom))return false;}
        else if(!files[type-1].open(f,r,type,zoom))return false;
        active[type]=i;return true;
    }
    bool payload(PageFile& f,Block b){
        if(b.size>60002)return false;
        if(b.size>packCap){packed.reset();packed.reset((uint8_t*)ps_malloc(std::max<unsigned>(Slot,b.size)));packCap=packed?std::max<unsigned>(Slot,b.size):0;}
        return packed && f.f.get(b.off,packed.get(),b.size) && mapCrc(packed.get(),b.size)==b.crc;
    }
    int shade(int a,int b,MapBuf<uint8_t>& slot){
        if(!select(1,index(floor3(a),floor3(b))))return -1;
        auto& f=files[0];Block h;if(!f.entry(a,b,true,h))return -1;
        if(!h.size)return unsigned(h.value)<=3?h.value:-1;
        if(unsigned(h.value)>3 || h.size>Slot || !payload(f,h))return -1;
        unsigned len=(h.value&1)?Slot:4096;
        if(!slot)slot.reset((uint8_t*)ps_malloc(Slot));
        auto out=slot.get();if(!out)return -1;
        if(h.value&2){if(len!=h.size)return -1;memcpy(out,packed.get(),len);}
        else if(tinfl_decompress_mem_to_mem(out,len,packed.get(),h.size,TINFL_FLAG_PARSE_ZLIB_HEADER)!=len)return -1;
        return 4+(h.value&1);
    }
public:
    void remove(){ctx=nullptr;heights.remove();wn=wh=0;std::fill_n(active,4,-1);for(auto& b:slots)b.reset();}
    bool open(MapBytes catalogue,void* context,Open fn,bool (*verify)(const char*,size_t,const char*),const char* hex){
        remove();if(catalogue.len!=4096 || !context || !fn || !verify || !hex)return false;
        if(!cat)cat.reset((uint8_t*)ps_malloc(4096));
        auto h=cat.get();if(!h || !catalogue.get(0,h,4096) || !verify((const char*)h,4096,hex) ||
            memcmp(h,"ERG1",4) || val<uint16_t>(h+4)!=1 || val<uint16_t>(h+8)!=Side || val<uint16_t>(h+10)!=Region || mapCrc(h,4092)!=val<uint32_t>(h+4092))return false;
        unsigned num=val<uint16_t>(h+6);x0=val<int16_t>(h+12);y0=val<int16_t>(h+14);nx=val<uint16_t>(h+16);ny=val<uint16_t>(h+18);cols=(nx+Region-1)/Region;
        int rows=(ny+Region-1)/Region;zoom=h[24];
        if(zoom<1 || zoom>12 || !num || num>21 || x0< -1500 || y0< -1500 || x0+nx>1500 || y0+ny>1500 || cols*rows!=int(num) || val<uint16_t>(h+20)!=cols || val<uint16_t>(h+22)!=rows)return false;
        for(unsigned i=0;i<num;++i){auto r=h+64+184*i;int x=x0+(int(i)%cols)*Region,y=y0+(int(i)/cols)*Region;
            if(val<int16_t>(r)!=x || val<int16_t>(r+2)!=y || val<int16_t>(r+4)!=std::min(x+Region,x0+nx) || val<int16_t>(r+6)!=std::min(y+Region,y0+ny))return false;
            for(int j=0;j<4;++j){auto n=val<uint32_t>(r+40+36*j);if(n<1024 || n>(1u<<30))return false;}}
        ctx=context;acquire=fn;return true;
    }
    bool load(int x,int y,ElevGrid& g){return select(0,index(x,y)) && heights.load(x,y,g);}
    bool owns(const ElevGrid& g)const{return g.cached==&heights;}
    // Fetch at most one block per visible square before drawing. tone() does arithmetic and RAM reads only.
    void window(float w,float s,float e,float n){
        wx=int(floorf(w/Shade));wy=int(floorf(s/Shade));wn=wh=0;
        int a=int(floorf(e/Shade))-wx+1,b=int(floorf(n/Shade))-wy+1;
        if(!ctx || a<=0 || b<=0 || a>MaxBlocks || b>MaxBlocks/a)return;
        wn=a;wh=b;for(int y=0;y<b;++y)for(int x=0;x<a;++x){int k=y*a+x;flags[k]=shade(wx+x,wy+y,slots[k]);if(flags[k]<4)slots[k].reset();}
    }
    __attribute__((always_inline)) int tone(float x,float y)const{
        // Integer conversion truncates. Correct the lower half of a cell
        // west or south of the origin before looking up the shade block.
        auto index=[](float v) __attribute__((always_inline)){
            v*=1.f/32;int k=int(v);return k-(v<k);
        };
        int i=index(x)-N*wx,j=index(y)-N*wy;
        if(unsigned(i)>=unsigned(wn*N) || unsigned(j)>=unsigned(wh*N))return -1;
        int k=(j/N)*wn+i/N,f=flags[k];if(f<4)return f;
        unsigned p=(N-1-j%N)*N+i%N;auto b=slots[k].get();
        if(f==5 && !(b[4096+p/8]&(128u>>(p%8))))return -1;
        return (b[p/4]>>(6-2*(p%4)))&3;
    }
    template<class Emit> bool contours(int x,int y,bool far,float w,float s,float e,float n,Emit emit){
        unsigned type=far?3:2;if(!select(type,index(x,y)))return false;
        auto& f=files[type-1];Block h;if(!f.entry(x,y,false,h))return false;
        if(!h.size)return h.value==0;
        if((h.value!=0 && h.value!=2) || h.size<3 || !payload(f,h))return false;
        auto b=packed.get();unsigned len=val<uint16_t>(b);b+=2;if(len<6 || len>60000)return false;
        if(h.value==2){if(len!=h.size-2)return false;}
        else{if(len>rawCap){unsigned need=(len+511)&~511u;raw.reset();raw.reset((uint8_t*)ps_malloc(need));rawCap=raw?need:0;}
            if(!raw || tinfl_decompress_mem_to_mem(raw.get(),len,b,h.size-2,TINFL_FLAG_PARSE_ZLIB_HEADER)!=len)return false;
            b=raw.get();}
        if(memcmp(b,"CVP1",4))return false;
        unsigned count=val<uint16_t>(b+4),pos=6;
        // Validate every line before the first ink stroke. A damaged block falls back to marching the height grid.
        for(unsigned z=0;z<count;++z){if(len-pos<12)return false;auto r=b+pos;unsigned ct=val<uint16_t>(r+2);pos+=12;
            if(ct<2 || ct>(len-pos)/4 || val<int16_t>(r)%200)return false;
            unsigned x0=val<uint16_t>(r+4),y0=val<uint16_t>(r+6),x1=val<uint16_t>(r+8),y1=val<uint16_t>(r+10);
            if(x0>x1 || y0>y1 || x1>Side/4 || y1>Side/4)return false;
            for(unsigned k=0;k<ct;++k,pos+=4){unsigned a=val<uint16_t>(b+pos),v=val<uint16_t>(b+pos+2);if(a<x0 || a>x1 || v<y0 || v>y1)return false;}}
        if(pos!=len)return false;
        pos=6;for(unsigned z=0;z<count;++z){auto r=b+pos;unsigned ct=val<uint16_t>(r+2);auto v=r+12;pos+=12+4*ct;
            if(4*val<uint16_t>(r+4)>e || 4*val<uint16_t>(r+6)>n || 4*val<uint16_t>(r+8)<w || 4*val<uint16_t>(r+10)<s)continue;
            for(unsigned k=1;k<ct;++k,v+=4)emit(4*val<uint16_t>(v),4*val<uint16_t>(v+2),4*val<uint16_t>(v+4),4*val<uint16_t>(v+6));}
        return true;
    }
};
}
