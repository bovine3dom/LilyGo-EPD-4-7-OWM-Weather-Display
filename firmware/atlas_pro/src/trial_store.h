// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <nvs.h>
#include "trial_journal.h"
#include <cstring>
namespace badge::trial {
template<class T> bool loadRecord(const char* key,T& dst){
    nvs_handle_t n;if(nvs_open("atlas_bench",NVS_READONLY,&n)!=ESP_OK)return false;
    size_t size=sizeof(T);T tmp{};bool ok=nvs_get_blob(n,key,&tmp,&size)==ESP_OK && size==sizeof(T) && tmp.valid();
    nvs_close(n);if(ok)std::memcpy(&dst,&tmp,sizeof(T));return ok;
}
template<class T> bool saveRecord(const char* key,const T& src){
    nvs_handle_t n;if(!src.valid() || nvs_open("atlas_bench",NVS_READWRITE,&n)!=ESP_OK)return false;
    bool ok=nvs_set_blob(n,key,&src,sizeof(T))==ESP_OK && nvs_commit(n)==ESP_OK;nvs_close(n);
    T read{};return ok && loadRecord(key,read) && !std::memcmp(&read,&src,sizeof(T));
}
struct Nvs {
    // IDF blobs use 32-byte entries, a chunk header and an index. Leave a page for reclamation
    // and space for rewriting a checkpoint. Only this test's old keys are reusable.
    static constexpr unsigned entries(size_t bytes){return 2+(bytes+31)/32;}
    bool room()const{
        nvs_stats_t s{};if(nvs_get_stats(nullptr,&s)!=ESP_OK)return false;
        size_t used=0;nvs_handle_t n;auto e=nvs_open("atlas_bench",NVS_READONLY,&n);
        if(e==ESP_OK){e=nvs_get_used_entry_count(n,&used);nvs_close(n);if(e!=ESP_OK)return false;}
        else if(e!=ESP_ERR_NVS_NOT_FOUND)return false;
        unsigned need=126+16+Steps*entries(sizeof(Stage))+entries(sizeof(Last))+entries(sizeof(Head))+
            entries(sizeof(Nap))+entries(sizeof(SleepResult))+1;
        return s.free_entries+used>=need;
    }
    template<class T> bool get(const char* key,T& dst){return loadRecord(key,dst);}
    template<class T> bool put(const char* key,const T& src){return saveRecord(key,src);}
};
}
