// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_layout.h"
namespace badge::card {
// Use a single 512-byte-sector FAT32 volume for ride writes. Map volumes retain their separate read-only adapter.
struct RideVolume {uint32_t start=0,count=0,id=0;};
template<class Read> bool rideVolume(uint32_t sectors,Read rd,RideVolume& out){
    alignas(4) uint8_t b[512];if(!sectors || !rd(0,b) || !sig(b))return false;
    auto fat=[&](uint32_t first,uint32_t cap){uint32_t total=u32(b+32),fatsz=u32(b+36),reserved=u16(b+14),spc=b[13],root=u32(b+44),nf=b[16];
        uint64_t base=reserved+uint64_t(nf)*fatsz;
        if(!sig(b) || (b[0]!=0xeb && b[0]!=0xe9) || u16(b+11)!=512 || !pow2(spc) || spc>128 || !reserved || (nf!=1 && nf!=2) ||
            u16(b+17) || u16(b+19) || u16(b+22) || u16(b+42) || !fatsz || total>cap || base>=total)return false;
        uint32_t clusters=(total-base)/spc;if(clusters<65525 || clusters>0xffffff5 || uint64_t(fatsz)*128<clusters+2 || root<2 || root-2>=clusters)return false;
        out={first,total,u32(b+67)};return true;};
    if(fat(0,sectors))return true;
    unsigned n=0;uint32_t first=0,cap=0;
    for(int i=0;i<4;i++){auto p=b+446+i*16;if(!p[4]){if(u32(p+8) || u32(p+12))return false;continue;}
        if(++n!=1 || (p[0] && p[0]!=128) || (p[4]!=11 && p[4]!=12))return false;
        first=u32(p+8);cap=u32(p+12);if(!first || !span(first,cap,sectors))return false;}
    return n==1 && rd(first,b) && fat(first,cap);
}
}
