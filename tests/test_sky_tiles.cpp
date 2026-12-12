// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/field_atlas/sky_tiles.hpp"
#include <cassert>
#include <vector>
#include <zlib.h>
using namespace field::sky;
uint32_t crc(const uint8_t* p,size_t n){return crc32(0,p,n);}
int main(){
    std::vector<uint8_t> data(1024+sizeof(Block)+2*sizeof(Profile));
    auto store=[&](size_t off,auto obj){
        obj.crc=crc(reinterpret_cast<const uint8_t*>(&obj),sizeof(obj)-4);
        memcpy(data.data()+off,&obj,sizeof(obj));
    };
    Header h{};memcpy(h.magic,"SKY1",4);h.bytes=data.size();h.x0=-32;h.y0=-64;h.cols=2;h.rows=1;store(0,h);
    Directory dir{};dir.offset[1]=1024;store(512,dir);
    Block b{};b.index=1;b.bits[0]=1;b.bits[31]=1u<<31;store(1024,b);
    Profile p{};p.key=1024;p.degrees[0]=Unknown;store(1160,p);p.key=2047;p.degrees[0]=40;store(1240,p);
    unsigned reads=0;
    auto read=[&](uint32_t off,void* out,size_t n){++reads;assert(off+n<=data.size());memcpy(out,data.data()+off,n);return true;};
    Reader r;
    assert(!r.open(data.size()-1,read,crc));assert(r.open(data.size(),read,crc));
    assert(!r.lookup(-33,-40,p,read,crc) && !r.lookup(-1,-33,p,read,crc));
    assert(r.lookup(0,-64,p,read,crc) && p.degrees[0]==Unknown);
    reads=0;assert(r.lookup(31,-33,p,read,crc) && p.degrees[0]==40 && reads==1);
    assert(!r.lookup(30,-33,p,read,crc) && !r.lookup(INT32_MAX,INT32_MIN,p,read,crc));
    for(auto at:{4,512,1028,1244}){
        data[at]^=1;assert(!r.open(data.size(),read,crc) || !r.lookup(31,-33,p,read,crc));data[at]^=1;
    }
    p.key=2047;p.degrees[0]=100;store(1240,p);
    assert(r.open(data.size(),read,crc) && !r.lookup(31,-33,p,read,crc));
}
