// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

namespace field::sky {
// Little endian. The 96 m grid uses the same vertices as the Z11 field elevation tiles.
constexpr int Step=96, Directions=72, Unknown=255;
struct Header {
    char magic[4]; uint32_t bytes; int32_t x0,y0; uint32_t cols,rows;
    uint8_t reserved[484]; uint32_t crc;
    uint32_t pages() const { return (cols*rows+125)/126; }
    bool key(int32_t x,int32_t y,uint32_t& out) const {
        int64_t i=int64_t(x)-x0,j=int64_t(y)-y0;
        if(i<0 || j<0 || i>=32LL*cols || j>=32LL*rows)return false;
        out=uint32_t(((j/32)*cols+i/32)*1024+(j%32)*32+i%32);
        return true;
    }
};
struct Directory { uint32_t page,offset[126],crc; };
struct Block { uint32_t index,bits[32],crc; };
struct Profile { uint32_t key; uint8_t degrees[Directions]; uint32_t crc; };
static_assert(sizeof(Header)==512 && sizeof(Directory)==512 && sizeof(Block)==136 && sizeof(Profile)==80);

// Read(offset, buffer, length) returns success. Crc(data, length) computes the standard CRC-32.
// A failed read supplies no evidence. Keep one directory page and one occupancy mask in RAM.
class Reader {
    Header h{}; Directory dir{}; Block block{};
    bool ready=false, havePage=false, haveBlock=false;
    template<class T,class Read,class Crc>
    bool checked(uint32_t off,T& obj,Read& read,Crc& crc) const {
        return off<=h.bytes && sizeof(T)<=h.bytes-off && read(off,&obj,sizeof(T)) &&
               obj.crc==crc(reinterpret_cast<const uint8_t*>(&obj),sizeof(T)-4);
    }
public:
    template<class Read,class Crc> bool open(uint32_t size,Read read,Crc crc){
        ready=havePage=haveBlock=false;
        if(size<1024 || !read(0,&h,sizeof(h)) || h.bytes!=size || std::memcmp(h.magic,"SKY1",4) ||
           h.crc!=crc(reinterpret_cast<const uint8_t*>(&h),508) || !h.cols || !h.rows ||
           uint64_t(h.cols)*h.rows>(1u<<22) || 512*(1+h.pages())>size)return false;
        return ready=true;
    }
    template<class Read,class Crc>
    bool lookup(int32_t x,int32_t y,Profile& out,Read read,Crc crc){
        uint32_t k;
        if(!ready || !h.key(x,y,k))return false;
        uint32_t b=k>>10, page=b/126;
        if(!havePage || dir.page!=page){
            havePage=haveBlock=false;
            if(!checked(512*(page+1),dir,read,crc) || dir.page!=page)return false;
            havePage=true;
        }
        uint32_t off=dir.offset[b%126];
        if(off<512*(1+h.pages()))return false;
        if(!haveBlock || block.index!=b){
            haveBlock=false;
            if(!checked(off,block,read,crc) || block.index!=b)return false;
            haveBlock=true;
        }
        unsigned row=(k>>5)&31,bit=1u<<(k&31);
        if(!(block.bits[row]&bit))return false;
        unsigned rank=__builtin_popcount(block.bits[row]&(bit-1));
        for(unsigned j=0;j<row;++j)rank+=__builtin_popcount(block.bits[j]);
        uint64_t at=uint64_t(off)+sizeof(Block)+rank*sizeof(Profile);
        if(at>UINT32_MAX || !checked(uint32_t(at),out,read,crc) || out.key!=k)return false;
        for(auto angle:out.degrees)if(angle>90 && angle!=Unknown)return false;
        return true;
    }
};
} // namespace field::sky
