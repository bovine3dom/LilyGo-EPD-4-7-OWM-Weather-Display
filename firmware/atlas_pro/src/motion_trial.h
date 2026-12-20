// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "packed_times.h"

namespace badge::card {
// Build a TP01 sample from the pages a private search actually requested.
// A zero entry goes through the original file, just as on a full pack.
class MotionSample {
    static constexpr unsigned Page=4096, Group=32, Block=3072;
    static void put32(uint8_t* p,uint32_t x){memcpy(p,&x,sizeof(x));}
public:
    MapBuf<uint8_t> bytes;
    unsigned size=0,stored=0,shuffled=0;
    template<class Read> bool build(const ObjectRef& ref,const uint32_t* pages,unsigned n,Read read){
        size=stored=shuffled=0;bytes.reset();
        if(!n || n>1024 || !ref.bytes || ref.bytes%Page || ref.bytes>(1u<<30))return false;
        auto count=ref.bytes/Page,groups=(count+Group-1)/Group;
        unsigned start=(64+16*groups+511)&~511u;
        MapBuf<uint8_t> blob((uint8_t*)ps_calloc(1,start+n*Block));
        MapBuf<uint8_t> hash((uint8_t*)ps_malloc(LZ4_sizeofState())),raw((uint8_t*)ps_malloc(Page)),
            planar((uint8_t*)ps_malloc(Page)),alternate((uint8_t*)ps_malloc(Block));
        if(!blob || !hash || !raw || !planar || !alternate)return false;
        auto h=blob.get();memcpy(h,"TP01",4);put32(h+4,ref.bytes);
        for(unsigned i=0;i<64;++i){
            char c=ref.hash[i];unsigned x=c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:16;
            if(x>15)return false;
            h[12+i/2]|=x<<(i%2?0:4);
        }
        auto encode=[&](uint8_t* src,uint8_t* dst){
            return LZ4_compress_fast_extState(hash.get(),(char*)src,(char*)dst+8,Page,Block-8,1);
        };
        auto sectors=[](unsigned length){return length?(length+8+511)/512:0u;};
        unsigned k=0,pos=start;
        for(unsigned g=0;g<groups;++g){
            auto index=h+64+16*g;put32(index,pos/512);
            while(k<n && pages[k]/Group==g){
                unsigned page=pages[k];
                if(page>=count || (k && page<=pages[k-1]) || !read(page,raw.get()))return false;
                ++k;
                auto src=raw.get(),out=h+pos;
                unsigned width=0,length=encode(src,out);
                if(!memcmp(src,"MVP1",4)){
                    constexpr unsigned widths[]={8,20,8,16};
                    unsigned table=sd::le16(src+8);if(table>=4)return false;
                    auto w=widths[table];auto p=planar.get();
                    memcpy(p,src,12);memcpy(p+Page-4,src+Page-4,4);p+=12;
                    for(unsigned i=0;i<w;++i)for(unsigned j=12+i;j<Page-4;j+=w)*p++=src[j];
                    unsigned m=encode(planar.get(),alternate.get());
                    if(m && (!length || sectors(m)<sectors(length))){
                        memcpy(out+8,alternate.get()+8,m);length=m;width=w;++shuffled;
                    }
                }
                if(!length)continue;
                unsigned span=sectors(length),bit=(page%Group)*3;
                index[4+bit/8]|=span<<(bit%8);
                if(bit%8>5)index[5+bit/8]|=span>>(8-bit%8);
                put32(out,length|(width<<16));put32(out+4,sd::crc32(src,Page,page));
                pos+=span*512;++stored;
            }
        }
        if(n!=k || !stored)return false;
        put32(h+8,pos);put32(h+44,mapCrc(h,start));size=pos;bytes=std::move(blob);return true;
    }
};
}
