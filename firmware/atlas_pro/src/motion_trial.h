// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "packed_times.h"

namespace badge::card {
// Keep only the TP01 directory between batches. Entries and payload CRCs
// always use the source page number, including across chunk boundaries.
class MotionPack {
    unsigned next=0,pages=0,groups=0,filled=0;
    static void put32(uint8_t* p,uint32_t x){memcpy(p,&x,sizeof(x));}
    void through(unsigned group){
        while(filled<=group)put32(index.get()+64+16*filled++,size/512);
    }
public:
    static constexpr unsigned Page=4096, Group=32, Block=3072;
    MapBuf<uint8_t> index;
    unsigned header=0,size=0,stored=0,shuffled=0;
    bool begin(const ObjectRef& ref){
        *this=MotionPack{};
        if(!ref.bytes || ref.bytes%Page || ref.bytes>(1u<<30))return false;
        pages=ref.bytes/Page;groups=(pages+Group-1)/Group;
        size=header=(64+16*groups+511)&~511u;
        index.reset((uint8_t*)ps_calloc(1,header));if(!index)return false;
        auto h=index.get();memcpy(h,"TP01",4);put32(h+4,ref.bytes);
        for(unsigned i=0;i<64;++i){
            char c=ref.hash[i];unsigned x=c>='0' && c<='9'?c-'0':c>='a' && c<='f'?c-'a'+10:16;
            if(x>15){index.reset();return false;}
            h[12+i/2]|=x<<(i%2?0:4);
        }
        return true;
    }
    // The full builder supplies consecutive numbers. The probe supplies
    // a sorted list; missing or incompressible pages use the original.
    template<class Read> bool append(unsigned first,unsigned n,const uint32_t* list,uint8_t* dst,unsigned capacity,Read read){
        if(!index || !dst || !n || n>capacity/Block || first<next || first>=pages || n>pages-first)return false;
        MapBuf<uint8_t> hash((uint8_t*)ps_malloc(LZ4_sizeofState())),raw((uint8_t*)ps_malloc(Page)),
            planar((uint8_t*)ps_malloc(Page)),alternate((uint8_t*)ps_malloc(Block));
        if(!hash || !raw || !planar || !alternate)return false;
        auto encode=[&](uint8_t* src,uint8_t* out){
            return LZ4_compress_fast_extState(hash.get(),(char*)src,(char*)out+8,Page,Block-8,1);
        };
        auto sectors=[](unsigned length){return length?(length+8+511)/512:0u;};
        for(unsigned k=0;k<n;++k){
            unsigned page=list?list[k]:first+k;
            auto src=raw.get();
            if(page>=pages || page<next || !read(page,src))return false;
            next=page+1;through(page/Group);
            unsigned width=0,length=encode(src,dst);
            if(!memcmp(src,"MVP1",4)){
                constexpr unsigned widths[]={8,20,8,16};
                unsigned table=sd::le16(src+8);if(table>=4)return false;
                auto w=widths[table];auto p=planar.get();
                memcpy(p,src,12);memcpy(p+Page-4,src+Page-4,4);p+=12;
                for(unsigned i=0;i<w;++i)for(unsigned j=12+i;j<Page-4;j+=w)*p++=src[j];
                unsigned m=encode(planar.get(),alternate.get());
                if(m && (!length || sectors(m)<sectors(length))){
                    memcpy(dst+8,alternate.get()+8,m);length=m;width=w;++shuffled;
                }
            }
            if(!length)continue;
            auto group=index.get()+64+16*(page/Group);
            unsigned span=sectors(length),bit=(page%Group)*3;
            group[4+bit/8]|=span<<(bit%8);
            if(bit%8>5)group[5+bit/8]|=span>>(8-bit%8);
            put32(dst,length|(width<<16));put32(dst+4,sd::crc32(src,Page,page));
            memset(dst+8+length,0,span*512-8-length);
            size+=span*512;dst+=span*512;++stored;
        }
        return true;
    }
    bool finish(){
        if(!index || !stored || sd::le32(index.get()+8))return false;
        through(groups-1);next=pages;
        put32(index.get()+8,size);put32(index.get()+44,mapCrc(index.get(),header));return true;
    }
};

class MotionSample {
public:
    MapBuf<uint8_t> bytes;
    unsigned size=0,stored=0,shuffled=0;
    template<class Read> bool build(const ObjectRef& ref,const uint32_t* pages,unsigned n,Read read){
        size=stored=shuffled=0;bytes.reset();MotionPack pack;
        if(!n || n>1024 || !pages || !pack.begin(ref))return false;
        unsigned room=n*MotionPack::Block;
        MapBuf<uint8_t> blob((uint8_t*)ps_malloc(pack.header+room));
        if(!blob || !pack.append(0,n,pages,blob.get()+pack.header,room,read) || !pack.finish())return false;
        memcpy(blob.get(),pack.index.get(),pack.header);
        size=pack.size;stored=pack.stored;shuffled=pack.shuffled;bytes=std::move(blob);return true;
    }
};
}
