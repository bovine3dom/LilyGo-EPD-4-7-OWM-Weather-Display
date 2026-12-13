// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_terrain.h"
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <lz4.h>

namespace badge::codec {
struct Span {unsigned off,n;};
struct PageSample {const char* layer;unsigned page,crc;Span src[4];};
#include "pages.h"

// Read independent, disjoint ranges through the actual FatFs and page cache.
// The mounted card stays read-only. Byte counts simulate aligned compressed
// records; decoder timings below use the exact sample payloads from flash.
inline bool transfers(card::TerrainCard& sd,Terrain& terrain){
    constexpr unsigned sectors[]={2,3,4,5,6,7,8,16,32,64},K=std::size(sectors),N=23;
    uint32_t cold[K][N],warm[K][N];
    MapBuf<uint8_t> data((uint8_t*)ps_malloc(32768));if(!data)return false;
    sd.invalidate();sd.beginBoard();
    bool ok=sd.open(terrain);auto file=sd.trackFile();
    unsigned off=0;
    for(unsigned j=0;j<N && ok;++j)for(unsigned i=0;i<K;++i){
        unsigned k=(i+j)%K,n=512*sectors[k];
        unsigned h=sd.hits();auto t=micros();ok=file.get(off,data.get(),n);
        cold[k][j]=micros()-t;
        if(!ok || h!=sd.hits()){ok=false;break;}
        t=micros();ok=file.get(off,data.get(),n);
        warm[k][j]=micros()-t;
        if(!ok || h+1!=sd.hits()){ok=false;break;}
        off+=n+2048;
    }
    sd.finish(terrain);
    if(!ok)return false;
    for(unsigned i=0;i<K;++i){
        std::sort(cold[i],cold[i]+N);std::sort(warm[i],warm[i]+N);
        Serial.printf("CODEC card bytes=%u miss_us=%u p95_us=%u hit_us=%u trials=%u\n",
            sectors[i]*512,cold[i][N/2],cold[i][N-2],warm[i][N/2],N);
    }
    return true;
}
inline void trial(card::TerrainCard& sd,Terrain& terrain){
    if(!transfers(sd,terrain)){Serial.println("CODEC card failed");return;}
    constexpr unsigned Page=4096,Trials=11;
    auto size=ZSTD_estimateDCtxSize();
    MapBuf<uint8_t> scratch((uint8_t*)ps_malloc(size+7)),hash((uint8_t*)ps_malloc(LZ4_sizeofState())),
        src((uint8_t*)ps_malloc(LZ4_compressBound(Page))),out((uint8_t*)ps_malloc(Page)),raw((uint8_t*)ps_malloc(Page));
    if(!scratch || !hash || !src || !out || !raw){Serial.println("CODEC heap failed");return;}
    auto context=ZSTD_initStaticDCtx((void*)((uintptr_t(scratch.get())+7)&~uintptr_t(7)),size);
    if(!context){Serial.println("CODEC workspace failed");return;}
    Serial.printf("CODEC context zstd=%u lz4=%u cases=%u trials=%u\n",unsigned(size),LZ4_sizeofState(),unsigned(std::size(samples)),Trials);
    unsigned checked=0;
    for(auto& test:samples){
        memcpy(raw.get(),bytes+test.src[0].off,Page);
        for(unsigned v=0;v<=4;++v){
            auto span=test.src[v%4];
            unsigned n=span.n;
            memcpy(src.get(),bytes+span.off,n);
            uint32_t costs[Trials],fills[Trials]{};
            for(unsigned j=0;j<=Trials;++j){
                unsigned fill=0;auto t=micros();
                if(v==4){
                    int len=LZ4_compress_fast_extState(hash.get(),(char*)raw.get(),(char*)src.get(),Page,LZ4_compressBound(Page),1);
                    fill=micros()-t;
                    if(len<=0){Serial.println("CODEC encode failed");return;}
                    n=len;
                }
                size_t used=Page;t=micros();
                if(!v)memcpy(out.get(),src.get(),n);
                else if(v==1)used=tinfl_decompress_mem_to_mem(out.get(),Page,src.get(),n,TINFL_FLAG_PARSE_ZLIB_HEADER);
                else if(v==2)used=ZSTD_decompressDCtx(context,out.get(),Page,src.get(),n);
                else used=LZ4_decompress_safe((const char*)src.get(),(char*)out.get(),n,Page);
                unsigned dt=micros()-t;
                if(used!=Page || mapCrc(out.get(),Page)!=test.crc || memcmp(out.get(),raw.get(),Page)){
                    Serial.printf("CODEC failed page=%u variant=%u\n",test.page,v);return;}
                ++checked;if(j){costs[j-1]=dt;fills[j-1]=fill;}
            }
            std::sort(costs,costs+Trials);std::sort(fills,fills+Trials);
            Serial.printf("CODEC page layer=%s id=%u v=%u bytes=%u us=%u encode_us=%u\n",test.layer,test.page,v,n,costs[Trials/2],fills[Trials/2]);
            delay(1);
        }
    }
    Serial.printf("CODEC complete checks=%u\n",checked);
}
}
