// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <cstring>

namespace badge::card {
// FatFs can walk a large file's cluster chain again on each backwards seek.
// Cache only the allocation table. Its contents are immutable for this read-only mount.
class FatCache {
    static constexpr unsigned Slots=256;
    uint32_t first=0,count=0,tag[Slots];
    uint8_t bytes[Slots][512];
public:
    uint32_t hits=0;
    void mount(uint32_t start,uint32_t sectors){
        first=start;count=sectors;hits=0;memset(tag,0xff,sizeof(tag));
    }
    template<class Fetch> bool get(uint32_t at,unsigned n,uint8_t* out,Fetch fetch){
        if(n!=1 || at<first || at-first>=count || at==UINT32_MAX)return fetch();
        unsigned i=at%Slots;
        if(tag[i]==at){++hits;memcpy(out,bytes[i],512);return true;}
        if(!fetch())return false;
        memcpy(bytes[i],out,512);tag[i]=at;return true;
    }
};
}
