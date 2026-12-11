// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
#include <cstring>
#include <algorithm>
namespace ridebook {
// Read(page, 4096-byte destination) returns true only after a complete read.
// Caller verifies the release manifest. Check its edition and each page before returning a link.
struct SectionPages {
    static constexpr unsigned Size=4096,Record=24,Per=170;
    enum Status {Found,Missing,Invalid};
    struct Link {uint32_t vehicle;uint16_t from,to;uint32_t service,stop,arr,dep;};
    alignas(4) uint8_t buf[Size]{};uint32_t count=0,pages=0,cached=0;bool ready=false;
    static uint16_t w(const uint8_t* p){return p[0]|uint16_t(p[1])<<8;}
    static uint32_t d(const uint8_t* p){return w(p)|uint32_t(w(p+2))<<16;}
    bool checked()const{
        uint32_t c=~0u;for(unsigned i=0;i<Size-4;++i){c^=buf[i];for(int j=0;j<8;++j)c=(c>>1)^((0u-(c&1))&0xedb88320u);}
        return ~c==d(buf+Size-4);
    }
    template<class Read> bool open(Read&& read,uint64_t bytes,const uint8_t (&edition)[32]){
        ready=false;cached=0;
        if(!read(0,buf) || !checked() || std::memcmp(buf,"BLH1",4) || w(buf+4)!=1 || w(buf+6)!=Record || std::memcmp(buf+16,edition,32))return false;
        count=d(buf+8);pages=d(buf+12);
        return ready=(pages==(uint64_t(count)+Per-1)/Per && bytes==(uint64_t(pages)+1)*Size);
    }
    Link item(unsigned i)const{auto p=buf+12+Record*i;return {d(p),w(p+4),w(p+6),d(p+8),d(p+12),d(p+16),d(p+20)};}
    static uint64_t key(uint32_t t,uint16_t s){return uint64_t(t)<<16|s;}
    template<class Read> bool page(Read& read,uint32_t n){
        if(cached==n)return true;cached=0;
        if(!read(n,buf) || !checked() || std::memcmp(buf,"BLD1",4) || d(buf+4)!=n || w(buf+10))return false;
        unsigned active=w(buf+8);if(active!=std::min<uint32_t>(Per,count-(n-1)*Per) || !active)return false;
        uint64_t last=0;for(unsigned i=0;i<active;++i){auto v=item(i);auto k=key(v.vehicle,v.from);
            if((i && k<=last) || v.to<=v.from || v.dep<v.arr)return false;last=k;}
        cached=n;return true;
    }
    template<class Read> Status lookup(Read&& read,uint32_t vehicle,uint16_t section,uint32_t service,uint32_t stop,Link& out){
        if(!ready)return Invalid;uint64_t want=key(vehicle,section);uint32_t lo=1,hi=pages+1;
        while(lo<hi){auto mid=lo+(hi-lo)/2;if(!page(read,mid))return Invalid;
            unsigned n=w(buf+8);auto a=item(0),b=item(n-1);
            if(want<key(a.vehicle,a.from)){hi=mid;continue;}if(want>key(b.vehicle,b.from)){lo=mid+1;continue;}
            unsigned l=0,h=n;while(l<h){unsigned m=(l+h)/2;auto v=item(m);if(key(v.vehicle,v.from)<want)l=m+1;else h=m;}
            auto v=item(l);if(v.vehicle!=vehicle || v.from!=section || v.service!=service || v.stop!=stop)return Missing;
            out=v;return Found;
        }
        return Missing;
    }
};
}
