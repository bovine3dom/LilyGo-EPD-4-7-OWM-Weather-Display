// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../firmware/atlas_pro/src/swiss_map.h"
#include "../firmware/atlas_pro/src/card_tracks.h"
#include "portrait_preview.h"
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <openssl/sha.h>
#include <vector>
using namespace badge;
namespace fs=std::filesystem;
struct Input {
    std::ifstream f;size_t len;uint64_t* reads;
    Input(fs::path p,uint64_t& r):f(p,std::ios::binary),len(fs::file_size(p)),reads(&r){}
    static bool get(const void* ptr,size_t at,void* out,size_t n){auto& f=*(Input*)ptr;++*f.reads;return bool(f.f.seekg(at).read((char*)out,n));}
    MapBytes bytes()const{return {this,len,get};}
};
static std::string hex(const uint8_t* v){const char d[]="0123456789abcdef";std::string s;for(int i=0;i<32;++i){s+=d[v[i]>>4];s+=d[v[i]&15];}return s;}
struct Files {
    fs::path root;uint64_t reads=0;std::array<std::unique_ptr<Input>,4> slots{};
    static bool open(void* ctx,unsigned j,const uint8_t* h,unsigned n,MapBytes& out){auto& s=*(Files*)ctx;auto key=hex(h);auto p=s.root/"objects"/key.substr(0,2)/(key+".bin");
        if(!fs::is_regular_file(p) || fs::file_size(p)!=n)return false;
        auto& f=s.slots.at(j);f=std::make_unique<Input>(p,s.reads);out=f->bytes();return true;}
};
static bool sha(const char* data,size_t n,const char* want){uint8_t h[32];SHA256((const uint8_t*)data,n,h);return hex(h)==std::string(want,64);}
