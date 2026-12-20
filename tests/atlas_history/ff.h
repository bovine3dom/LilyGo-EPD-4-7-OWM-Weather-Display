// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <filesystem>
#include <cassert>
#include <cstdio>
namespace fs=std::filesystem;
using BYTE=unsigned char;
using UINT=unsigned;
constexpr int FR_OK=0,FR_EXIST=1,FR_NO_FILE=2,FR_NO_PATH=3,FA_READ=1,FA_WRITE=2,FA_CREATE_NEW=4,AM_DIR=16;
inline bool shortWrite=false,badRename=false,badRead=false;
struct FF_DIR {fs::directory_iterator iter;};
struct FILINFO {char fname[256];int fattrib;unsigned fsize;};
struct FIL {FILE* f;};
constexpr int FA_OPEN_EXISTING=0;
inline int f_stat(const char* p,FILINFO* info){
    if(!fs::exists(p))return fs::exists(fs::path(p).parent_path())?FR_NO_FILE:FR_NO_PATH;
    info->fsize=fs::is_regular_file(p)?fs::file_size(p):0;return FR_OK;
}
inline int f_mkdir(const char* p){return fs::create_directory(p)?0:FR_EXIST;}
inline int f_opendir(FF_DIR* d,const char* p){if(!fs::is_directory(p))return FR_NO_PATH;d->iter=fs::directory_iterator(p);return 0;}
inline int f_readdir(FF_DIR* d,FILINFO* e){
    if(d->iter==fs::directory_iterator()){e->fname[0]=0;return 0;}
    std::snprintf(e->fname,sizeof(e->fname),"%s",d->iter->path().filename().c_str());
    e->fattrib=d->iter->is_directory()?AM_DIR:0;++d->iter;return 0;
}
inline int f_closedir(FF_DIR*){return 0;}
inline int f_open(FIL* f,const char* p,int mode){
    assert(mode==FA_READ || mode==(FA_WRITE|FA_CREATE_NEW) || mode==FA_WRITE);
    f->f=fopen(p,mode==FA_READ?"rb":mode==FA_WRITE?"r+b":"wbx");return f->f?0:FR_NO_FILE;
}
inline int f_close(FIL* f){return fclose(f->f);}
inline int f_rename(const char* p,const char* to){assert(!fs::exists(to));return badRename?-1:std::rename(p,to);}
inline unsigned f_size(FIL* f){auto at=ftell(f->f);fseek(f->f,0,SEEK_END);auto n=ftell(f->f);fseek(f->f,at,SEEK_SET);return n;}
inline int f_lseek(FIL* f,unsigned pos){return fseek(f->f,pos,SEEK_SET);}
inline unsigned f_tell(FIL* f){return ftell(f->f);}
inline int f_read(FIL* f,void* p,UINT n,UINT* read){*read=fread(p,1,n,f->f);if(badRead && *read)*(BYTE*)p^=1;return 0;}
inline int f_write(FIL* f,const void* p,UINT n,UINT* put){*put=fwrite(p,1,n-shortWrite,f->f);return 0;}
