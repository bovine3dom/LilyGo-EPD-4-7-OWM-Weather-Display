// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"
#include <lz4.h>

namespace badge::card {
// Optional TP01 sidecar. Offsets refer to whole sectors. Each 16-byte group
// gives the start sector and 32 three-bit lengths. Zero selects the original.
class PackedTimes {
    static constexpr unsigned Page=4096, Group=32, Sector=512, Header=64;
    struct Index {
        MapBuf<uint8_t> data;
        bool disabled=false;
        unsigned length=0;
        bool open(MapBytes file,const ObjectRef& ref){
            unsigned size=((Header+16*((ref.bytes/Page+Group-1)/Group)+511)/Sector)*Sector;
            if(file.len<size || file.len%Sector || file.len>size+ref.bytes)return false;
            MapBuf<uint8_t> index((uint8_t*)ps_malloc(size));
            auto p=index.get();
            if(!p)return false;
            for(unsigned pos=0;pos<size;pos+=32768)
                if(!file.get(pos,p+pos,std::min(32768u,size-pos)))return false;
            if(memcmp(p,"TP01",4) || sd::le32(p+4)!=ref.bytes || sd::le32(p+8)!=file.len ||
               !RideLookup::matches(p+12,ref))return false;
            unsigned crc=sd::le32(p+44);memset(p+44,0,4);
            if(mapCrc(p,size)!=crc)return false;
            length=file.len;data=std::move(index);return true;
        }
        unsigned locate(unsigned page,unsigned& sector)const{
            auto group=data.get()+Header+16*(page/Group);
            sector=sd::le32(group);
            unsigned bits=0;
            for(unsigned i=0;i<=page%Group;++i){
                // Reset at each byte-aligned group of eight entries.
                if(!(i%8)){
                    auto b=group+4+3*(i/8);
                    bits=sd::le16(b)|(unsigned(b[2])<<16);
                }
                if(i==page%Group)return bits&7;
                sector+=bits&7;bits>>=3;
            }
            return 0;
        }
    };
    Index tables[2*RideRefs::Tables];
    MapBuf<uint8_t> scratch;
    bool unpack(MapBytes file,unsigned page,unsigned sector,unsigned count,uint8_t* out){
        if(count>6 || sector>=file.len/Sector)return false;
        if(!scratch)scratch.reset((uint8_t*)ps_malloc(Page+6*Sector));
        auto p=scratch.get();
        if(!p || !file.get(sector*Sector,p,count*Sector))return false;
        unsigned n=sd::le16(p),width=sd::le16(p+2);
        if(!n || n>count*Sector-8 || (width && (width>24 || 4080%width)))return false;
        auto raw=width?p+6*Sector:out;
        if(LZ4_decompress_safe((const char*)p+8,(char*)raw,n,Page)!=Page)return false;
        if(width){
            memcpy(out,raw,12);memcpy(out+Page-4,raw+Page-4,4);
            auto src=raw+12;
            for(unsigned i=0;i<width;++i)
                for(unsigned j=12+i;j<Page-4;j+=width)out[j]=*src++;
        }
        return sd::crc32(out,Page,page)==sd::le32(p+4);
    }
public:
    void clear(){for(auto& table:tables)table=Index{};scratch.reset();}
    // Called only for a cache miss. The normal timetable reader still checks
    // every decoded page's identity, table, row count and edition-seeded CRC.
    template<class Open>
    bool get(const RideRefs& refs,const ObjectRef& ref,unsigned at,void* out,unsigned n,Open open){
        if(n!=Page || at%Page || ref.bytes%Page || at>=ref.bytes)return false;
        for(unsigned i=0;i<2*RideRefs::Tables;++i){
            const auto& obj=i<RideRefs::Tables?refs.times[i]:refs.motion[i-RideRefs::Tables];
            if(ref.bytes!=obj.bytes || memcmp(ref.hash,obj.hash,64))continue;
            auto& t=tables[i];
            if(t.disabled)return false;
            auto file=open(i>=RideRefs::Tables);
            if(!file.src || (!t.data && !t.open(file,ref)) || file.len!=t.length){
                t.disabled=true;return false;
            }
            unsigned sector=0,count=t.locate(at/Page,sector);
            if(!count)return false;
            if(unpack(file,at/Page,sector,count,(uint8_t*)out))return true;
            t.disabled=true;return false;
        }
        return false;
    }
};
}
