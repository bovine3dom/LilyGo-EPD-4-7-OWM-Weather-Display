// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "sd_diskio.h"
#include <string>
inline std::string root;
inline int faultAt=-1;
using FRESULT=int;
constexpr int FR_OK=0,FA_READ=1;
struct FIL {FILE* f=nullptr;unsigned size=0;};
struct FATFS {unsigned fs_type=3,fatbase=32,fsize=2560;};
struct FF_DIR {};
struct FILINFO {};
inline int f_mount(FATFS*,const char*,int){return 0;}
inline int f_opendir(FF_DIR*,const char*){return 0;}
inline int f_readdir(FF_DIR*,FILINFO*){return 0;}
inline int f_closedir(FF_DIR*){return 0;}
inline int f_open(FIL* f,const char* path,int mode){
    assert(mode==FA_READ && SPI.active && !f->f && !strncmp(path,"1:/",3));
    f->f=fopen((root+(path+2)).c_str(),"rb");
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
    *read=fread(out,1,n,f->f);return 0;
}
