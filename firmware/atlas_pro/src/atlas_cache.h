// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_edition.h"
#include "elevation.h"

namespace badge::card {
// Cache immutable object ranges, never FAT locations. A hit can run with SPI completely off.
// Keep 512-byte index pages separate so a long contour block cannot evict the directory.
template<unsigned Bytes,unsigned Limit> class RangeCache {
    struct Slot {char hash[65];uint32_t at,n,used;uint8_t data[Bytes];};
    MapBuf<Slot> slots[Limit];uint32_t age=0;
    Slot* find(const ObjectRef& ref,uint32_t at,unsigned n){
        for(auto& s:slots)if(s && s->used && s->at==at && s->n==n && !memcmp(ref.hash,s->hash,64))return s.get();
        return nullptr;
    }
    Slot* acquire(){
        Slot* oldest=nullptr;
        for(auto& s:slots){
            if(!s){s.reset((Slot*)ps_malloc(sizeof(Slot)));if(s)return s.get();break;}
            if(!s->used)return s.get();
            if(!oldest || s->used<oldest->used)oldest=s.get();
        }
        return oldest;
    }
public:
    void clear(){for(auto& s:slots)s.reset();age=0;}
    bool get(const ObjectRef& ref,uint32_t at,uint8_t* out,unsigned n){
        if(age>UINT32_MAX-2*Limit)clear();
        for(unsigned i=0;i<n;i+=Bytes){unsigned k=std::min(n-i,Bytes);auto s=find(ref,at+i,k);
            if(!s)return false;
            s->used=++age;memcpy(out+i,s->data,k);
        }
        return true;
    }
    void put(const ObjectRef& ref,uint32_t at,const uint8_t* data,unsigned n){
        for(unsigned i=0;i<n;i+=Bytes){unsigned k=std::min(n-i,Bytes);auto s=find(ref,at+i,k);
            if(!s)s=acquire();
            if(!s)return;
            memcpy(s->hash,ref.hash,65);s->at=at+i;s->n=k;s->used=++age;memcpy(s->data,data+i,k);
        }
    }
};
class AtlasCache {
    RangeCache<512,64> index;
    // A terrain redraw and a station lookup share this LRU. Allow each
    // working set about 384 KiB before one starts to evict the other.
    RangeCache<4096,192> blocks;
public:
    uint32_t hits=0,bytes=0;
    void clear(){index.clear();blocks.clear();}
    template<class Fetch> bool get(const ObjectRef& ref,uint32_t at,void* out,unsigned n,Fetch fetch){
        if(!out || !n || n>60002 || at>ref.bytes || n>ref.bytes-at)return false;
        auto p=static_cast<uint8_t*>(out);
        if(n<=512?index.get(ref,at,p,n):blocks.get(ref,at,p,n)){++hits;bytes+=n;return true;}
        // Keep contiguous physical reads together, including payloads that span many cache slots.
        if(!fetch())return false;
        if(n<=512)index.put(ref,at,p,n);else blocks.put(ref,at,p,n);
        return true;
    }
};
}
