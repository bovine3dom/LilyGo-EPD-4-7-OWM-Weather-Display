// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_edition.h"
#include "elevation.h"

namespace badge::card {
// Cache immutable object ranges, never FAT locations. A hit can run with SPI completely off.
// Keep 512-byte index pages separate so a long contour block cannot evict the directory.
template<unsigned Bytes,unsigned Limit,unsigned Base=Limit> class RangeCache {
    struct Slot {char hash[65];uint32_t at,n;Slot *next,*older,*newer;uint8_t data[Bytes];};
    MapBuf<Slot> slots[Limit];
    Slot* table[Limit]{};Slot* oldest=nullptr;Slot* newest=nullptr;
    unsigned used=0;
    static unsigned bucket(const char* hash,uint32_t at){
        uint32_t first;memcpy(&first,hash,4);
        return (first*2654435761u+(at>>9))%Limit;
    }
    void detach(Slot* s){
        if(s->older)s->older->newer=s->newer;else oldest=s->newer;
        if(s->newer)s->newer->older=s->older;else newest=s->older;
    }
    void touch(Slot* s){
        s->newer=nullptr;s->older=newest;
        if(newest)newest->newer=s;else oldest=s;
        newest=s;
    }
    Slot* find(const ObjectRef& ref,uint32_t at,unsigned n){
        for(auto s=table[bucket(ref.hash,at)];s;s=s->next)if(s->at==at && s->n==n && !memcmp(ref.hash,s->hash,64)){
            if(s!=newest){detach(s);touch(s);}
            return s;
        }
        return nullptr;
    }
    Slot* acquire(const ObjectRef& ref,uint32_t at,unsigned n){
        bool grow=used<Limit;
#if defined(ARDUINO_ARCH_ESP32)
        // Leave headroom for a second journey, rail graph and map plane.
        if(used>=Base && grow)grow=ESP.getFreePsram()>=1152*1024+sizeof(Slot);
#endif
        Slot* s=grow?(Slot*)ps_malloc(sizeof(Slot)):nullptr;
        if(s)slots[used++].reset(s);
        else{
            s=oldest;if(!s)return nullptr;
            detach(s);
            auto it=&table[bucket(s->hash,s->at)];
            while(*it!=s)it=&(*it)->next;
            *it=s->next;
        }
        auto& head=table[bucket(ref.hash,at)];
        s->next=head;head=s;touch(s);
        memcpy(s->hash,ref.hash,65);s->at=at;s->n=n;return s;
    }
public:
    void clear(){
        while(used)slots[--used].reset();
        memset(table,0,sizeof(table));oldest=newest=nullptr;
    }
    bool get(const ObjectRef& ref,uint32_t at,uint8_t* out,unsigned n){
        for(unsigned i=0;i<n;i+=Bytes){unsigned k=std::min(n-i,Bytes);auto s=find(ref,at+i,k);
            if(!s)return false;
            memcpy(out+i,s->data,k);
        }
        return true;
    }
    void put(const ObjectRef& ref,uint32_t at,const uint8_t* data,unsigned n){
        for(unsigned i=0;i<n;i+=Bytes){unsigned k=std::min(n-i,Bytes);auto s=find(ref,at+i,k);
            if(!s)s=acquire(ref,at+i,k);
            if(!s)return;
            memcpy(s->data,data+i,k);
        }
    }
};
class AtlasCache {
public:
    // Keep the search I/O budget independent of optional warm pages.
    static constexpr unsigned PayloadBlocks=544;
#ifdef H752_SD_FAST
    // A dense moving query uses 718 distinct pages including the clocks.
    static constexpr unsigned WarmBlocks=736;
#else
    static constexpr unsigned WarmBlocks=PayloadBlocks;
#endif
private:
    RangeCache<512,64> index;
    RangeCache<4096,WarmBlocks,PayloadBlocks> blocks;
public:
#ifdef H752_READ_TRACE
    inline static void (*look)(const ObjectRef&,uint32_t,unsigned)=nullptr;
#endif
    uint32_t hits=0,bytes=0;
    void clear(){index.clear();blocks.clear();}
    template<class Fetch> bool get(const ObjectRef& ref,uint32_t at,void* out,unsigned n,Fetch fetch){
        if(!out || !n || n>60002 || at>ref.bytes || n>ref.bytes-at)return false;
#ifdef H752_READ_TRACE
        if(look)look(ref,at,n);
#endif
        auto p=static_cast<uint8_t*>(out);
        if(n<=512?index.get(ref,at,p,n):blocks.get(ref,at,p,n)){++hits;bytes+=n;return true;}
        // Keep contiguous physical reads together, including payloads that span many cache slots.
        if(!fetch())return false;
        if(n<=512)index.put(ref,at,p,n);else blocks.put(ref,at,p,n);
        return true;
    }
};
}
