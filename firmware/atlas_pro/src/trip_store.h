// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <nvs.h>
#include "../../../tools/ridebook/ride_session.hpp"
#include "../../../tools/ridebook/journal.hpp"
namespace badge {
struct Store {
    nvs_handle_t handle=0;bool opened=false,missing=false;
    explicit Store(bool writing){auto e=nvs_open("atlas_ride_v1",writing?NVS_READWRITE:NVS_READONLY,&handle);
        opened=e==ESP_OK;missing=!writing && e==ESP_ERR_NVS_NOT_FOUND;}
    ~Store(){if(opened)nvs_close(handle);}
    int read(unsigned slot,uint8_t* out,size_t cap){
        if(!opened)return missing?0:-1;
        char key[]={'r',char('0'+slot),0};size_t len=cap;
        auto e=nvs_get_blob(handle,key,out,&len);return e==ESP_ERR_NVS_NOT_FOUND?0:e==ESP_OK && len<=cap?int(len):-1;
    }
    bool write(unsigned slot,const uint8_t* p,size_t len){
        char key[]={'r',char('0'+slot),0};
        return opened && nvs_set_blob(handle,key,p,len)==ESP_OK && nvs_commit(handle)==ESP_OK;
    }
};
// The open ride stays in RAM during light sleep. Flash holds the eight saved summaries.
inline void exportRides(){
    Store store(false);uint8_t buf[ridebook::MaxRecord];
    for(unsigned i=0;store.opened && i<ridebook::SavedSlots;++i){
        int n=store.read(i,buf,sizeof(buf));if(n<=0 || !ridebook::valid_record(buf,n))continue;
        Serial.print("TRP1 ");for(int j=0;j<n;++j)Serial.printf("%02x",buf[j]);Serial.println();
    }
    Serial.println("TRP1 end");
}
}
