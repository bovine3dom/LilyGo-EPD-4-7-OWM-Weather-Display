// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "sd_diskio.h"
#include <string>
inline std::string root;
inline int faultAt=-1;
using FRESULT=int;
constexpr int FR_OK=0,FA_READ=1;
struct FIL {FILE* f=nullptr;unsigned size=0;bool packed=false,paint=false;};
#ifdef H752_SD_FAST
enum class Sidecar { Missing, IndexFault, BlockFault, Good };
inline Sidecar sidecar=Sidecar::Good;
inline unsigned sidecarReads[9]{},sidecarIndex=0,sidecarShuffle=0,paintBytes=0;
#endif
struct FATFS {unsigned fs_type=3,fatbase=32,fsize=2560;};
struct FF_DIR {};
struct FILINFO {};
inline int f_mount(FATFS*,const char*,int){return 0;}
inline int f_opendir(FF_DIR*,const char*){return 0;}
inline int f_readdir(FF_DIR*,FILINFO*){return 0;}
inline int f_closedir(FF_DIR*){return 0;}
inline int f_open(FIL* f,const char* path,int mode){
    assert(mode==FA_READ && SPI.active && !f->f && !strncmp(path,"1:/",3));
    auto location=root+(path+2);
#ifdef H752_SD_FAST
    f->packed=f->paint=false;
    if(!strncmp(path+2,"/FIELDATLAS/fast/",17)){
        if(sidecar==Sidecar::Missing)return 1;
        if(auto fast=std::getenv("LILY_TEST_FAST"))location=std::string(fast)+(path+2);
        f->packed=location.substr(location.size()-4)==".lz4";
        f->paint=location.substr(location.size()-4)==".p96";
    }
#endif
    f->f=fopen(location.c_str(),"rb");
    if(!f->f)return 1;
    ++opens;fseek(f->f,0,SEEK_END);f->size=ftell(f->f);rewind(f->f);return 0;
}
inline int f_close(FIL* f){assert(f->f && SPI.active);--opens;fclose(f->f);f->f=nullptr;return 0;}
inline unsigned f_size(FIL* f){return f->size;}
inline int f_lseek(FIL* f,unsigned at){return fseek(f->f,at,SEEK_SET);}
inline unsigned f_tell(FIL* f){return ftell(f->f);}
inline int f_read(FIL* f,void* out,UINT n,UINT* read){
    assert(SPI.active);
    if(faultAt==0){*read=0;return 1;}
    if(faultAt>0)--faultAt;
    *read=fread(out,1,n,f->f);
#ifdef H752_SD_FAST
    if(f->paint && *read==n){
        paintBytes+=n;
        if(sidecar==Sidecar::IndexFault && ftell(f->f)==long(n))((uint8_t*)out)[0]^=1;
        if(sidecar==Sidecar::BlockFault && ftell(f->f)>long(n) && memcmp(out,"IX96",4))((uint8_t*)out)[0]^=1;
    }
    if(f->packed && *read==n){
        auto p=(uint8_t*)out;
        assert(n%512==0);
        if(n>4096 || ftell(f->f)==long(n)){
            sidecarIndex+=n;
            if(sidecar==Sidecar::IndexFault)p[12]^=1;
        }else{
            ++sidecarReads[n/512];sidecarShuffle+=(p[2]!=0);
            if(sidecar==Sidecar::BlockFault)p[4]^=1;
        }
    }
#endif
    return 0;
}
