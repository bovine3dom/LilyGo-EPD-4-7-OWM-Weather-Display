// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "journey_files.h"

namespace badge::history {
// RID rows remain on the card. Only the section of a file belonging to
// the journey may enter the input queue. Close SPI before invoking fusion.
class Reader {
    static constexpr unsigned Block=128;
    FlightRow buffer[Block];
public:
    template<class Next> bool read(const char* drive,uint32_t folder,uint32_t file,uint32_t& at,uint32_t limit,Next consume){
        char name[64];snprintf(name,sizeof(name),"%s/FIELDLOG/%08lX/%08lX.RID",drive,(unsigned long)folder,(unsigned long)file);
        FIL f{};if(f_open(&f,name,FA_READ)!=FR_OK)return false;
        auto run=[&](){
            uint32_t end=limit?limit:f_size(&f);
            if(end<=at || end>f_size(&f) || end>(1u<<20) || (end-at)%sizeof(FlightRow) ||
               f_lseek(&f,at)!=FR_OK || f_tell(&f)!=at)return false;
            while(at<end){
                UINT n=std::min(unsigned(sizeof(buffer)),end-at),got=0;
                if(f_read(&f,buffer,n,&got)!=FR_OK || got!=n)return false;
                for(unsigned i=0;i<n/sizeof(FlightRow);++i){
                    auto& r=buffer[i];if(!Snapshot::valid(r))return false;
                    at+=sizeof(FlightRow);
                    if(!consume(r,at-sizeof(FlightRow)))return true;
                }
            }
            at=0;return true;
        };
        bool ok=run();return f_close(&f)==FR_OK && ok;
    }
};
// Import uses the actual NVS record and the original SD files. The USB
// request names a split and the checksum of that summary plus every row
// through the split. Serial never supplies a filename or file contents.
struct Import {
    Header h;
    Reader reader;
    Index index;
    uint8_t raw[ridebook::MaxRecord]{};
    unsigned length=0;
    static uint32_t update(uint32_t v,const uint8_t* p,unsigned n){
        for(unsigned i=0;i<n;++i){v^=p[i];for(int b=0;b<8;++b)v=(v>>1)^((0u-(v&1u))&0xedb88320u);}
        return v;
    }
    template<class Yield> bool scan(const char* drive,uint32_t folder,unsigned split,uint32_t expected,Yield yield){
        if(!split || !folder || !ridebook::valid_record(raw,length))return false;
        auto start=ridebook::u64(raw+12);if(!start)return false;
        uint32_t crc=update(~0u,raw,length);unsigned seen=0;bool begun=false,valid=false;
        for(uint32_t file=1;seen<split && file;++file){
            uint32_t at=0;
            if(!reader.read(drive,folder,file,at,0,[&](const FlightRow& r,uint32_t offset){
                crc=update(crc,reinterpret_cast<const uint8_t*>(&r),sizeof(r));
                if(!(offset%10240))yield();
                if(r.kind==5){
                    if(++seen==split){valid=!(r.flags&64) && (!r.utc || r.utc>=start);return false;}
                }else if(seen+1==split){
                    begun|=r.utc>=start;
                    if(begun)index.batch(folder,file,offset,&r,1);
                }
                return true;
            }))return false;
        }
        return valid && ~crc==expected && index.sources.valid() && index.visible && !index.missed;
    }
    bool save(const char* drive,uint32_t token){
        return Files::publish(drive,index,token,h,true,[&](unsigned seq){return h.fromFlash(seq,token,raw,length,index);});
    }
};
}
