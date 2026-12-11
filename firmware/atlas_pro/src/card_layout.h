// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <cstring>
namespace badge::card {
enum class Fs { Unknown,Fat,Exfat,Ext,Ntfs };
inline const char* name(Fs f){static const char* n[]={"unknown","FAT","exFAT","ext-family","NTFS"};return n[unsigned(f)];}
inline uint16_t u16(const uint8_t* b){return b[0]|unsigned(b[1])<<8;}
inline uint32_t u32(const uint8_t* b){return u16(b)|uint32_t(u16(b+2))<<16;}
inline uint64_t u64(const uint8_t* b){return u32(b)|uint64_t(u32(b+4))<<32;}
struct Volume {uint32_t start=0,sectors=0;Fs fs=Fs::Unknown;bool rootSectorRead=false;};
struct Layout {const char* table="unknown";Volume volumes[8]{};unsigned n=0;bool sector0=false;};
inline bool span(uint64_t at,uint64_t n,uint32_t cap){return n && at<cap && n<=cap-at;}
inline bool sig(const uint8_t* b){return b[510]==0x55 && b[511]==0xaa;}
inline bool pow2(unsigned n){return n && !(n&(n-1));}
// All offsets below are 512-byte physical sectors. Expose sector reads as the only operation.
template<class Read> Fs volume(Volume& v,Read read){
    alignas(4) uint8_t b[512];auto get=[&](uint32_t off){return off<v.sectors && read(v.start+off,b);};
    if(!get(0))return Fs::Unknown;
    if(sig(b)){
        if(!memcmp(b+3,"EXFAT   ",8) && b[108]>=9 && b[108]<=12 && b[109]<=25-b[108]){
            uint32_t mul=1u<<(b[108]-9),spc=1u<<b[109],heap=u32(b+88),clusters=u32(b+92),root=u32(b+96);uint64_t len=u64(b+72);
            if(len && len<=v.sectors/mul && clusters && root>=2 && root-2<clusters && heap && uint64_t(clusters)*spc+heap<=len){
                v.rootSectorRead=get(uint32_t((heap+uint64_t(root-2)*spc)*mul));return Fs::Exfat;}}
        if(!memcmp(b+3,"NTFS    ",8) && u16(b+11)>=512 && pow2(u16(b+11)))return Fs::Ntfs;
        unsigned bps=u16(b+11),spc=b[13],reserved=u16(b+14),fats=b[16],root=u16(b+17);uint32_t total=u16(b+19)?u16(b+19):u32(b+32);
        uint32_t size=u16(b+22)?u16(b+22):u32(b+36);
        if((b[0]==0xeb || b[0]==0xe9) && pow2(bps) && bps>=512 && bps<=4096 && pow2(spc) && spc<=128 && reserved && (fats==1 || fats==2) && size && total && total<=v.sectors/(bps/512) &&
           uint64_t(reserved)+uint64_t(fats)*size+(uint32_t(root)*32+bps-1)/bps<total)return Fs::Fat;
    }
    if(get(2) && u16(b+56)==0xef53 && u32(b+4) && u32(b+24)<=6)return Fs::Ext;
    return Fs::Unknown;
}
template<class Read> Layout inspect(uint32_t sectors,Read read){
    Layout a;alignas(4) uint8_t b[512];if(!sectors || !read(0,b))return a;a.sector0=true;
    auto add=[&](uint64_t start,uint64_t count){if(a.n>=8 || !span(start,count,sectors))return;
        auto& v=a.volumes[a.n++];v.start=uint32_t(start);v.sectors=uint32_t(count);v.fs=volume(v,read);};
    Volume whole{0,sectors};whole.fs=volume(whole,read);
    if(whole.fs!=Fs::Unknown){a.table="whole-card";a.volumes[a.n++]=whole;return a;}
    if(!sig(b))return a;
    bool gpt=false;for(int i=0;i<4;++i)gpt|=b[446+16*i+4]==0xee;
    if(gpt){a.table="GPT";if(sectors<3 || !read(1,b) || memcmp(b,"EFI PART",8) || u32(b+12)<92 || u32(b+12)>512)return a;
        uint64_t start=u64(b+72);unsigned entries=u32(b+80),stride=u32(b+84);
        if(!entries || !stride || stride<128 || stride>512 || 512%stride || start<2)return a;
        // Inspect at most sixteen directory entries. A damaged partition table cannot request an arbitrary scan.
        for(unsigned i=0;i<entries && i<16 && a.n<8;++i){uint64_t sec=start+i/(512/stride);if(sec<start || sec>=sectors || !read(uint32_t(sec),b))break;
            auto e=b+(i%(512/stride))*stride;uint8_t any=0;for(int j=0;j<16;++j)any|=e[j];uint64_t first=u64(e+32),last=u64(e+40);
            if(any && first && last>=first && last<sectors)add(first,last-first+1);}
    }else{
        for(int i=0;i<4;++i){auto e=b+446+16*i;if((e[0]==0 || e[0]==128) && e[4] && u32(e+8))add(u32(e+8),u32(e+12));}
        if(a.n)a.table="MBR";
    }return a;
}
}
