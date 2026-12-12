// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "elevation.h"
namespace badge {
// North-first 64 x 64 shade cells in each 2,048 m square. Cache only the visible close view.
class CloseRelief {
    const uint8_t* data=nullptr;unsigned count=0;MapBuf<uint8_t> slots;size_t cap=0;
    int x0=0,y0=0,w=0,h=0;bool good[64]{};
    const uint8_t* row(unsigned i)const{return data+16+16*i;}
public:
    bool open(const uint8_t* src,size_t len){
        data=nullptr;w=h=0;count=0;if(!src || len<32 || memcmp(src,"HAT1",4) || val<uint32_t>(src+8)!=len)return false;
        unsigned n=val<uint32_t>(src+4);if(!n || n>6000 || 16+16*n>len || mapCrc(src+16,16*n)!=val<uint32_t>(src+12))return false;
        size_t off=16+16*n;int px=-1001,py=-1001;
        for(unsigned i=0;i<n;++i){auto s=src+16+16*i;int x=val<int16_t>(s),y=val<int16_t>(s+2);unsigned a=val<uint32_t>(s+4),z=val<uint32_t>(s+8);
            if(x<px || (px==x && y<=py) || a!=off || !z || z>1100 || off+z>len)return false;
            off+=z;px=x;py=y;}
        if(off!=len)return false;
        data=src;count=n;return true;
    }
    unsigned tiles()const{return count;}
    void window(float left,float bottom,float right,float top){
        w=h=0;if(!count)return;
        x0=int(floorf(left/2048));y0=int(floorf(bottom/2048));int nx=int(floorf(right/2048))-x0+1,ny=int(floorf(top/2048))-y0+1;
        if(nx<=0 || ny<=0 || nx*ny>64)return;
        size_t bytes=nx*ny*1024;if(bytes>cap){slots.reset((uint8_t*)ps_malloc(bytes));cap=slots?bytes:0;}if(!slots)return;
        w=nx;h=ny;
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){int k=y*w+x;good[k]=false;unsigned lo=0,hi=count;
            while(lo<hi){unsigned mid=(lo+hi)/2;auto r=row(mid);int a=val<int16_t>(r),b=val<int16_t>(r+2);
                if(a<x+x0 || (a==x+x0 && b<y+y0))lo=mid+1;else hi=mid;}
            if(lo==count)continue;
            auto r=row(lo);if(val<int16_t>(r)!=x+x0 || val<int16_t>(r+2)!=y+y0)continue;
            const uint8_t* src=data+val<uint32_t>(r+4);unsigned z=val<uint32_t>(r+8);
            good[k]=mapCrc(src,z)==val<uint32_t>(r+12) && tinfl_decompress_mem_to_mem(slots.get()+1024*k,1024,src,z,TINFL_FLAG_PARSE_ZLIB_HEADER)==1024;
        }
    }
    bool complete()const{return w && h && std::all_of(good,good+w*h,[](bool ok){return ok;});}
    int tone(float x,float y)const{
        int i=int(floorf(x/32))-64*x0,j=int(floorf(y/32))-64*y0;
        if(unsigned(i)>=unsigned(w*64) || unsigned(j)>=unsigned(h*64))return -1;
        int k=(j/64)*w+i/64;if(!good[k])return -1;
        return (slots.get()[1024*k+16*(63-j%64)+(i%64)/4]>>(6-2*(i%4)))&3;
    }
};
}
