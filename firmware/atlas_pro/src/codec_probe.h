// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <esp_timer.h>
#include <esp32s3/rom/miniz.h>
#include <algorithm>
#include <cstring>
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <lz4.h>
#include "../../../tools/ridebook/ride_record.hpp"
extern "C" const unsigned char atlasCodecBytes[];
namespace badge {
struct CodecSpan {unsigned offset,bytes;};
struct CodecSample {const char* group;unsigned index,raw,crc;CodecSpan span[5];};
#include "codec_samples.h"
class CodecProbe {
    static constexpr unsigned Cases=sizeof(codecSamples)/sizeof(*codecSamples),Variants=5,N=21;
    uint32_t first[Cases][Variants]{},times[Cases][Variants][N]{},last=0;unsigned job=0;bool finished=false,started=false;
    void* memory=nullptr;ZSTD_DCtx* ctx=nullptr;uint8_t* out=nullptr;
    uint8_t* loan=nullptr;size_t loanSize=0;void (*changeLoan)(bool)=nullptr;bool borrowed=false;
    void stop(){if(borrowed){changeLoan(false);borrowed=false;}else{free(out);free(memory);}out=nullptr;memory=nullptr;ctx=nullptr;finished=true;}
    void remember(){Preferences prefs;if(prefs.begin("field-codec",false)){prefs.putUInt("complete",CodecCookie);prefs.end();}}
public:
    void offerScratch(uint8_t* p,size_t bytes,void (*change)(bool)){loan=p;loanSize=bytes;changeLoan=change;}
    void tick(uint32_t now,bool usb,bool available){
        if(finished)return;
        if(!usb){if(started){Serial.println("CODECBENCH unplugged");stop();}return;}
        if(!available || now<75000 || (started && now-last<25))return;
        if(!started){
            Preferences prefs;bool done=false;if(prefs.begin("field-codec",true)){done=prefs.getUInt("complete",0)==CodecCookie;prefs.end();}
            if(done){finished=true;return;}
            unsigned maxOut=0;for(auto& sample:codecSamples)maxOut=std::max(maxOut,sample.raw);
            size_t bytes=ZSTD_estimateDCtxSize();unsigned largest=ESP.getMaxAllocPsram();memory=ps_malloc(bytes+7);out=(uint8_t*)ps_malloc(maxOut);
            if((!memory || !out) && loan && changeLoan && loanSize>=bytes+maxOut+15){
                free(memory);free(out);changeLoan(true);borrowed=true;memory=loan;out=(uint8_t*)((uintptr_t(loan)+bytes+15)&~uintptr_t(7));
            }
            if(memory)ctx=ZSTD_initStaticDCtx((void*)((uintptr_t(memory)+7)&~uintptr_t(7)),bytes);
            if(!ctx || !out){Serial.printf("CODECBENCH allocation-failed required=%u largest=%u output=%u\n",unsigned(bytes),largest,maxOut);stop();return;}
            Serial.printf("CODECBENCH begin cpu_mhz=%u zstd_context_psram=%u output_psram=%u trials=%u cookie=%08x largest_psram=%u scratch=%s\n",
                getCpuFrequencyMhz(),unsigned(bytes),maxOut,N,CodecCookie,largest,borrowed?"zone-loan":"heap");started=true;
        }
        unsigned trial=job/(Cases*Variants),slot=job%(Cases*Variants),c=(slot+trial)%Cases,v=(slot/Cases+trial)%Variants;
        const auto& s=codecSamples[c];auto span=s.span[v];auto src=atlasCodecBytes+span.offset;
        auto at=esp_timer_get_time();size_t size;
        if(v<2)size=tinfl_decompress_mem_to_mem(out,s.raw,src,span.bytes,TINFL_FLAG_PARSE_ZLIB_HEADER);
        else if(v<4)size=ZSTD_decompressDCtx(ctx,out,s.raw,src,span.bytes);
        else size=size_t(LZ4_decompress_safe((const char*)src,(char*)out,span.bytes,s.raw));
        uint32_t us=uint32_t(esp_timer_get_time()-at);
        if(size!=s.raw || ridebook::record_crc(out,s.raw)!=s.crc){Serial.printf("CODECBENCH mismatch case=%u codec=%u\n",c,v);stop();return;}
        if(!trial)first[c][v]=us;else times[c][v][trial-1]=us;
        last=millis();if(++job==(N+1)*Cases*Variants){
            for(unsigned i=0;i<Cases;++i)for(unsigned j=0;j<Variants;++j){auto a=times[i][j];std::sort(a,a+N);
                Serial.printf("CODECTIME case=%u tile=%u raw=%u codec=%u bytes=%u first_us=%lu median_us=%lu p95_us=%lu\n",
                    i,codecSamples[i].index,codecSamples[i].raw,j,codecSamples[i].span[j].bytes,(unsigned long)first[i][j],(unsigned long)a[N/2],(unsigned long)a[(95*N+99)/100-1]);}
            remember();Serial.printf("CODECBENCH done checked=%u\n",job);stop();
        }
    }
};
}
