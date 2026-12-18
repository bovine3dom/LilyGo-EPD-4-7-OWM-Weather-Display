// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "journey_archive.h"
#include <ff.h>

namespace badge::history {
// The caller owns a guarded RideCard mount for the duration of one action.
// A directory scan reads IDs only. Open one summary or one forecast at a time.
class Files {
    static bool read(FIL& f,void* out,UINT size){UINT got=0;return f_read(&f,out,size,&got)==FR_OK && got==size;}
    static bool seek(FIL& f,unsigned pos){return f_lseek(&f,pos)==FR_OK && f_tell(&f)==pos;}
    static void path(char (&out)[64],const char* drive,uint32_t id){
        snprintf(out,sizeof(out),"%s/RAILTRIP/%08lX.TRJ",drive,(unsigned long)id);
    }
    template<class Work> static bool opened(const char* name,BYTE mode,Work work){
        FIL f{};if(f_open(&f,name,mode)!=FR_OK)return false;
        bool ok=work(f);return f_close(&f)==FR_OK && ok;
    }
    template<class Visit> static bool scan(const char* drive,Visit visit){
        char dir[32];snprintf(dir,sizeof(dir),"%s/RAILTRIP",drive);
        FF_DIR d{};auto rc=f_opendir(&d,dir);
        if(rc==FR_NO_PATH || rc==FR_NO_FILE)return true;
        if(rc!=FR_OK)return false;
        FILINFO info{};bool ok=true;
        while((rc=f_readdir(&d,&info))==FR_OK && info.fname[0]){
            auto s=info.fname;
            if((info.fattrib&AM_DIR) || strlen(s)!=12 || strcmp(s+8,".TRJ") || strspn(s,"0123456789ABCDEF")!=8)continue;
            uint32_t seq=strtoul(s,nullptr,16);
            if(seq && !visit(seq)){ok=false;break;}
        }
        return f_closedir(&d)==FR_OK && rc==FR_OK && ok;
    }
    static bool load(const char* drive,unsigned seq,Header& h){
        char name[64];path(name,drive,seq);
        return opened(name,FA_READ,[&](FIL& f){return read(f,&h,sizeof(h)) && h.valid(seq,f_size(&f));});
    }
public:
    static unsigned space(const Index& index){return Header::Bytes+sizeof(Ref)*index.size();}
    // Publish only after closing and checking every byte. CREATE_NEW and
    // rename keep a partial write separate from all published journeys.
    static bool save(const char* drive,const Index& index,const ridebook::RideMeter& end,ridebook::Identity id,
                     const MeasuredStops& stops,uint32_t token,Header& scratch){
        return publish(drive,index,token,scratch,false,[&](unsigned seq){
            id.sequence=seq;return scratch.build(id,end,stops,index,token);
        });
    }
    template<class Build> static bool publish(const char* drive,const Index& index,uint32_t token,Header& scratch,bool importing,Build build){
        char dir[32];snprintf(dir,sizeof(dir),"%s/RAILTRIP",drive);
        auto rc=f_mkdir(dir);if(rc!=FR_OK && rc!=FR_EXIST)return false;
        uint32_t last=0;
        if(!scan(drive,[&](uint32_t k){last=std::max(k,last);return true;}) || last==UINT32_MAX)return false;
        if(importing && last && load(drive,last,scratch) && scratch.token==token)return true;
        if(!build(last+1))return false;
        char temp[64],name[64];path(name,drive,last+1);
        snprintf(temp,sizeof(temp),"%s/%08lX.TMP",dir,(unsigned long)esp_random());
        auto content=[&](auto emit){return emit(&scratch,sizeof(scratch)) && index.each(emit);};
        if(!opened(temp,FA_WRITE|FA_CREATE_NEW,[&](FIL& f){
            return content([&](const void* p,UINT n){UINT done=0;return f_write(&f,p,n,&done)==FR_OK && done==n;});
        }))return false;
        if(!opened(temp,FA_READ,[&](FIL& f){
            return f_size(&f)==space(index) && content([&](const void* p,UINT n){
                alignas(4) uint8_t bytes[512];auto src=static_cast<const uint8_t*>(p);
                while(n){UINT step=std::min(n,UINT(sizeof(bytes)));
                    if(!read(f,bytes,step) || memcmp(src,bytes,step))return false;
                    n-=step;src+=step;
                }
                return true;
            });
        }))return false;
        if(f_rename(temp,name)==FR_OK)return true;
        // A missing acknowledgement can still follow a successful rename.
        return load(drive,last+1,scratch) && scratch.token==token;
    }
    static bool get(const char* drive,unsigned rank,Header& h,unsigned& count){
        count=0;
        if(!scan(drive,[&](uint32_t){++count;return true;}))return false;
        if(rank>=count)return true;
        std::unique_ptr<uint32_t,decltype(&free)> ids(static_cast<uint32_t*>(ps_malloc(count*sizeof(uint32_t))),free);
        unsigned n=0;
        if(!ids || !scan(drive,[&](uint32_t k){if(n==count)return false;ids.get()[n++]=k;return true;}) || n!=count)return false;
        std::sort(ids.get(),ids.get()+count);
        return load(drive,ids.get()[count-rank-1],h);
    }
    // A cached window for an older RTJ1 is optional. Bind it to the whole
    // original header. Never rewrite a published archive to add metadata.
    struct Cache {
        uint32_t header;Window window;uint32_t crc;
        uint32_t check()const{return ridebook::record_crc(reinterpret_cast<const uint8_t*>(this),offsetof(Cache,crc));}
    };
    static void cachePath(char (&name)[64],const char* drive,unsigned seq){
        snprintf(name,sizeof(name),"%s/RAILTRIP/%08lX.BND",drive,(unsigned long)seq);
    }
    static bool cached(const char* drive,const Header& h,Window& w){
        char name[64];cachePath(name,drive,h.sequence);Cache c{};
        if(!opened(name,FA_READ,[&](FIL& f){return f_size(&f)==sizeof(c) && read(f,&c,sizeof(c));}) ||
           c.header!=h.crc || c.check()!=c.crc || !c.window.valid())return false;
        w=c.window;return true;
    }
    static bool cache(const char* drive,const Header& h,const Window& w){
        if(!w.valid())return false;
        char name[64];cachePath(name,drive,h.sequence);
        Cache c{h.crc,w,0};c.crc=c.check();
        if(!opened(name,FA_WRITE|FA_CREATE_NEW,[&](FIL& f){
            UINT n=0;return f_write(&f,&c,sizeof(c),&n)==FR_OK && n==sizeof(c);
        }))return false;
        Window check;return cached(drive,h,check);
    }
    static bool frame(const char* drive,const Header& h,unsigned i,Snapshot& s){
        if(i>=h.frames)return false;
        Ref ref{};char name[64];path(name,drive,h.sequence);
        if(!opened(name,FA_READ,[&](FIL& f){
            uint32_t crc;
            return f_size(&f)==sizeof(Header)+sizeof(Ref)*h.frames && seek(f,offsetof(Header,crc)) &&
                read(f,&crc,sizeof(crc)) && crc==h.crc && seek(f,sizeof(Header)+sizeof(Ref)*i) && read(f,&ref,sizeof(ref));
        }))return false;
        if(!ref.folder || !ref.file || ref.offset%sizeof(FlightRow))return false;
        snprintf(name,sizeof(name),"%s/FIELDLOG/%08lX/%08lX.RID",drive,(unsigned long)ref.folder,(unsigned long)ref.file);
        return opened(name,FA_READ,[&](FIL& f){
            return ref.offset<f_size(&f) && seek(f,ref.offset) && read(f,&s.h,sizeof(s.h)) && s.h.groups<=s.Max &&
                (!s.h.groups || read(f,s.points,sizeof(FlightRow)*s.h.groups)) && s.check(ref);
        });
    }
};
}
