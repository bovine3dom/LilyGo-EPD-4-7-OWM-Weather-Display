// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
namespace badge {
// 1-degree roots and six levels of shared 2x2 nodes. All tables stay in mapped flash.
class WorldZones {
    struct Section {const uint8_t* p=nullptr;unsigned n=0;};
    Section root,nodes[6],zones,names,groups,times,limit;
    static unsigned word(const uint8_t* p){return p[0]|unsigned(p[1])<<8;}
    static uint32_t dword(const uint8_t* p){return word(p)|uint32_t(word(p+2))<<16;}
public:
    bool begin(const uint8_t* data,size_t n){
        *this={};if(n<8 || std::memcmp(data,"FATL\1\0",6))return false;
        unsigned sections=word(data+6);if(sections>64 || n<8+16*sections)return false;
        auto get=[&](const char* tag)->Section{
            for(unsigned i=0;i<sections;++i){auto e=data+8+16*i;if(std::memcmp(tag,e,4))continue;
                unsigned off=dword(e+4),size=dword(e+8);if(off<=n && size<=n-off)return {data+off,size};}
            return {};
        };
        root=get("ROOT");zones=get("ZONE");names=get("NAME");groups=get("GRUP");times=get("TIME");limit=get("LIMT");
        for(unsigned i=0;i<6;++i){char k[]="NOD0";k[3]+=i;nodes[i]=get(k);if(!nodes[i].p || nodes[i].n%8)return false;}
        if(root.n!=2*360*180 || zones.n<4 || zones.n%4 || !names.n || names.p[names.n-1] ||
           groups.n<4 || groups.n%2 || times.n%6 || limit.n!=8){root={};return false;}
        return true;
    }
    int locate(double lat,double lon)const{
        if(!root.p || !(lat>=-90 && lat<=90 && lon>=-180 && lon<=180))return -1;
        unsigned x=std::min(unsigned((lon+180)*64),23039u),y=std::min(unsigned((90-lat)*64),11519u);
        unsigned v=word(root.p+2*((y>>6)*360+(x>>6))),n=zones.n/4;
        for(int k=5;v>=n && k>=0;--k){
            unsigned next=4*(v-n)+2*((y>>k)&1)+((x>>k)&1);
            if(next>=nodes[k].n/2)return -1;
            v=word(nodes[k].p+2*next);
        }
        return v<n?int(v):-1;
    }
    const char* name(int id)const{
        if(unsigned(id)>=zones.n/4)return "";
        unsigned off=word(zones.p+4*id+2);return off<names.n?(const char*)(names.p+off):"";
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
    bool fix(int zone,uint32_t epoch){
        if(zone<0 || !epoch)return false;
        if(zone==id){pending=-1;return false;}
        if(id>=0 && (zone!=pending || seen==epoch || epoch<seen || epoch-seen>10)){
            pending=zone;seen=epoch;return false;}
        id=zone;pending=-1;return true;
    }
};
}
