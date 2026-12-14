// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "atlas_cache.h"
#include "card_schedule.h"
#include <lz4.h>

namespace badge::card {
// The H3-sorted file stores four ink levels per byte. The raster directory
// locates the owner even when a rotated corner crosses an H3 parent boundary.
class PaintTiles {
    static constexpr unsigned Block=4096;
    MapBuf<uint8_t> work;
    ObjectRef stream{};
    unsigned length=0,tag=0,nx=0,ny=0;
    int x0=0,y0=0;
    bool disabled=false;
    bool open(MapBytes f,const TerrainRef& refs){
        if(!f.src || f.len<1024 || f.len>(1u<<30) || f.len%512)return false;
        work.reset((uint8_t*)ps_malloc(Block+512+3072));
        auto h=work.get();
        if(!h || !f.get(0,h,512) || memcmp(h,"IP96",4) || sd::le32(h+12)!=f.len ||
           !RideLookup::matches(h+16,refs.regions) || mapCrc(h,508)!=sd::le32(h+508))return false;
        x0=val<int16_t>(h+4);y0=val<int16_t>(h+6);nx=sd::le16(h+8);ny=sd::le16(h+10);
        if(!nx || !ny || nx>262144/ny || 1+(nx*ny+30)/31>f.len/512)return false;
        tag=sd::le32(h+508);length=f.len;
        // The edition digest names the virtual stream of decoded, row-major tiles.
        // Object reads use their individual hashes in the same cache.
        memcpy(stream.hash,refs.digest,65);stream.bytes=nx*ny*Block;
        return true;
    }
    template<class Open>
    bool decode(Open file,AtlasCache& cache,unsigned id,uint8_t* out,bool& missing){
        auto read=[&](unsigned at,uint8_t* dest,unsigned n){
            auto f=file();
            return f.len==length && f.get(at,dest,n);
        };
        unsigned page=1+id/31;
        auto idx=out+Block;
        if(!cache.get(stream,page*512,idx,512,[&](){
            return read(page*512,idx,512) && !memcmp(idx,"IX96",4) && sd::le32(idx+4)==page &&
                   sd::le32(idx+8)==tag && mapCrc(idx,508)==sd::le32(idx+508);
        }))return false;
        auto r=idx+12+16*(id%31);
        unsigned pos=sd::le32(r+4),n=sd::le32(r+8);
        if(!n){
            if(pos || sd::le32(r+12))return false;
            if(sd::le32(r)==UINT32_MAX){missing=true;return false;}
            if(sd::le32(r))return false;
            memset(out,0,Block);return true;
        }
        if(pos%512 || pos/512<1+(nx*ny+30)/31)return false;
        if(n==Block){
            if(!read(pos,out,n))return false;
        }else{
            auto buf=idx+512;
            if(n>3072 || !read(pos,buf,(n+511)&~511u) ||
               LZ4_decompress_safe((const char*)buf,(char*)out,n,Block)!=Block)return false;
        }
        return sd::crc32(out,Block,id)==sd::le32(r+12);
    }
public:
    void clear(){*this=PaintTiles{};}
    template<class Open>
    const uint8_t* get(AtlasCache& cache,const TerrainRef& refs,int x,int y,Open file){
        if(disabled)return nullptr;
        if(!length && !open(file(),refs)){disabled=true;return nullptr;}
        if(unsigned(x-x0)>=nx || unsigned(y-y0)>=ny)return nullptr;
        unsigned id=(y-y0)*nx+(x-x0);
        auto p=work.get();
        bool missing=false;
        if(!cache.get(stream,id*Block,p,Block,[&](){return decode(file,cache,id,p,missing);})){
            disabled=!missing;return nullptr;
        }
        return p;
    }
};
}
