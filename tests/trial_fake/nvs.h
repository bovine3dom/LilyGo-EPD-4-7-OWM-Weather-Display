// SPDX-License-Identifier: GPL-3.0-only
// Test double for the subset of IDF NVS used by atlas_bench. Commits replace files atomically.
#pragma once
#include <filesystem>
#include <fstream>
#include <vector>
#include <cstring>
using nvs_handle_t=unsigned;
constexpr int ESP_OK=0,ESP_ERR_NVS_NOT_FOUND=1,NVS_READONLY=0,NVS_READWRITE=1;
struct nvs_stats_t{size_t free_entries,used_entries,total_entries;};
namespace nvtest {
inline std::filesystem::path dir,key;inline std::vector<char> pending;
inline bool failCommit=false;inline size_t freeEntries=600,owned=0;
}
inline int nvs_get_stats(const char*,nvs_stats_t* s){*s={nvtest::freeEntries,630-nvtest::freeEntries,630};return ESP_OK;}
inline int nvs_get_used_entry_count(nvs_handle_t,size_t* n){*n=nvtest::owned;return ESP_OK;}
inline int nvs_open(const char* ns,int,nvs_handle_t* h){if(std::strcmp(ns,"atlas_bench"))return 3;*h=1;return ESP_OK;}
inline void nvs_close(nvs_handle_t){nvtest::pending.clear();}
inline int nvs_set_blob(nvs_handle_t,const char* key,const void* p,size_t n){
    nvtest::key=nvtest::dir/key;auto b=static_cast<const char*>(p);nvtest::pending.assign(b,b+n);return ESP_OK;
}
inline int nvs_commit(nvs_handle_t){
    if(nvtest::failCommit)return 3;auto tmp=nvtest::dir/"inflight";
    {std::ofstream f(tmp,std::ios::binary);if(!f.write(nvtest::pending.data(),nvtest::pending.size()))return 3;}
    std::filesystem::rename(tmp,nvtest::key);return ESP_OK;
}
inline int nvs_get_blob(nvs_handle_t,const char* key,void* p,size_t* n){
    std::ifstream in(nvtest::dir/key,std::ios::binary|std::ios::ate);if(!in)return ESP_ERR_NVS_NOT_FOUND;
    auto size=size_t(in.tellg());if(size>*n)return 3;*n=size;in.seekg(0);
    return in.read(static_cast<char*>(p),size)?ESP_OK:3;
}
