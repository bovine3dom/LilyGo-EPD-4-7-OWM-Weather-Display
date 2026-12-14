// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
namespace badge {
// 1-degree roots and six levels of shared 2x2 nodes. All tables stay in mapped flash.
class WorldZones {
public:
    static constexpr unsigned Page=8192, Transitions=40960, Scratch=7*Page+Transitions;
    using Inflate=bool (*)(uint8_t*,size_t,const uint8_t*,size_t);
private:
    struct Section {const uint8_t* p=nullptr;unsigned n=0,bytes=0;};
    Inflate expand=nullptr;
    uint8_t* cache=nullptr;
    mutable unsigned loaded[7]{};
    Section root,nodes[6],zones,names,groups,times,limit;
    static unsigned word(const uint8_t* p){return p[0]|unsigned(p[1])<<8;}
    static uint32_t dword(const uint8_t* p){return word(p)|uint32_t(word(p+2))<<16;}
    unsigned spatial(const Section& s,unsigned level,unsigned pos)const{
        if(!expand)return word(s.p+pos);
        auto page=pos/Page;
        auto out=cache+Page*level;
        auto desc=s.p+4+5*page;
        unsigned mode=desc[4],n=std::min(Page,s.n-page*Page);
        if(loaded[level]!=page+1){
            unsigned offset=dword(desc),stride=mode&127;
            unsigned end=n==s.n-page*Page?s.bytes:dword(desc+5);
            loaded[level]=0;
            if(offset<4+5*((s.n+Page-1)/Page) || end>s.bytes || offset>=end ||
               ((mode&128)?(stride>1 || n%8):(stride && stride!=2 && stride!=8)) ||
               !expand(out,n,s.p+offset,end-offset))return UINT32_MAX;
            if(stride)for(unsigned j=stride;j<n;++j)out[j]+=out[j-stride];
            loaded[level]=page+1;
        }
        // Read a little-endian ID directly from adjacent columns. No transpose buffer.
        if(mode&128){
            unsigned rows=n/8,lo=(pos%8)*rows+(pos%Page)/8;
            return out[lo]|unsigned(out[lo+rows])<<8;
        }
        return word(out+pos%Page);
    }
public:
    bool begin(const uint8_t* data,size_t n,uint8_t* scratch=nullptr,Inflate decode=nullptr){
        *this={};if(!data || n<8 || std::memcmp(data,decode?"ZPG4\1\0":"FATL\1\0",6) || (decode && !scratch))return false;
        cache=scratch;expand=decode;
        unsigned sections=word(data+6);if(sections>64 || n<8+16*sections)return false;
        auto get=[&](const char* tag)->Section{
            for(unsigned i=0;i<sections;++i){auto e=data+8+16*i;if(std::memcmp(tag,e,4))continue;
                unsigned off=dword(e+4),size=dword(e+8);if(off<=n && size<=n-off)return {data+off,size};}
            return {};
        };
        auto grid=[&](const char* tag)->Section{
            auto s=get(tag);if(!expand)return s;
            if(s.n<4)return {};
            unsigned raw=dword(s.p);
            if(!raw || raw>2000000 || 4+5*((raw+Page-1)/Page)>s.n)return {};
            return {s.p,raw,s.n};
        };
        root=grid("ROOT");zones=get("ZONE");names=get("NAME");groups=get("GRUP");times=get("TIME");limit=get("LIMT");
        for(unsigned i=0;i<6;++i){char k[]="NOD0";k[3]+=i;nodes[i]=grid(k);if(!nodes[i].p || nodes[i].n%8){root={};return false;}}
        if(expand){
            if(times.n<5){root={};return false;}
            unsigned bytes=dword(times.p);auto out=cache+7*Page;
            if(!bytes || bytes>Transitions || !expand(out,bytes,times.p+4,times.n-4)){root={};return false;}
            times={out,bytes};
        }
        if(root.n!=2*360*180 || zones.n<4 || zones.n%4 || !names.n || names.p[names.n-1] ||
           groups.n<4 || groups.n%2 || times.n%6 || limit.n!=8){root={};return false;}
        return true;
    }
    int locate(double lat,double lon)const{
        if(!root.p || !(lat>=-90 && lat<=90 && lon>=-180 && lon<=180))return -1;
        unsigned x=std::min(unsigned((lon+180)*64),23039u),y=std::min(unsigned((90-lat)*64),11519u);
        unsigned v=spatial(root,6,2*((y>>6)*360+(x>>6))),n=zones.n/4;
        for(int k=5;v>=n && k>=0;--k){
            if(v==UINT32_MAX)return -1;
            unsigned next=4*(v-n)+2*((y>>k)&1)+((x>>k)&1);
            if(next>=nodes[k].n/2)return -1;
            v=spatial(nodes[k],k,2*next);
        }
        return v<n?int(v):-1;
    }
    const char* name(int id)const{
        if(unsigned(id)>=zones.n/4)return "";
        unsigned off=word(zones.p+4*id+2);return off<names.n?(const char*)(names.p+off):"";
    }
    unsigned count()const{return zones.n/4;}
    int find(const char* label)const{
        if(label && *label)for(unsigned i=0;i<zones.n/4;++i)if(!std::strcmp(label,name(i)))return int(i);
        return -1;
    }
    static constexpr int Unknown=2000;
    int offset(int id,int64_t utc)const{
        if(unsigned(id)>=zones.n/4 || !limit.p || utc<dword(limit.p) || utc>=dword(limit.p+4))return Unknown;
        unsigned g=word(zones.p+4*id);if(g+1>=groups.n/2)return Unknown;
        unsigned l=word(groups.p+2*g),h=word(groups.p+2*g+2);if(h>times.n/6 || l>=h || dword(times.p+6*l)>utc)return Unknown;
        while(h-l>1){unsigned m=(l+h)/2;if(dword(times.p+6*m)<=utc)l=m;else h=m;}
        return int16_t(word(times.p+6*l+4));
    }
};
struct ZoneLatch {
    int id=-1,pending=-1;uint32_t seen=0;
    // The map's last well-supported civil clock can span several rides.
    // Only the confirmed zone goes to flash. A forecast is never a GPS vote.
    int projected=-1;
    int display()const{return projected>=0?projected:id;}
    void handset(int zone,bool requested){
        // The phone's OS can still be set to the country of departure.
        // Automatic requests seed an unlocated clock. Explicit sync can replace it.
        if(zone<0 || (!requested && (seen || projected>=0)))return;
        *this={};id=zone;
    }
    bool fix(int zone,uint32_t epoch){
        if(zone<0 || !epoch)return false;
        if(zone!=id && id>=0 && (zone!=pending || seen==epoch || epoch<seen || epoch-seen>10)){
            pending=zone;seen=epoch;return false;}
        bool changed=zone!=id;
        id=zone;pending=projected=-1;seen=epoch;return changed;
    }
};
}
