// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>
#include <Wire.h>
#include <nvs.h>
#include <driver/gpio.h>
#include "touch_ui.h"
namespace badge {
// H752-01 GT911 on the existing 39/40 bus. Poll the data-ready latch. A blank
// status means "no new report"; only a ready report with zero contacts is a release.
class PanelTouch : public TouchReport {
    static constexpr int Reset=9,Irq=3;uint8_t addr=0x5d;unsigned w=0,h=0;
    bool read(uint16_t reg,uint8_t* dst,uint8_t n){
        Wire.beginTransmission(addr);Wire.write(uint8_t(reg>>8));Wire.write(uint8_t(reg));
        if(Wire.endTransmission(false)!=0 || Wire.requestFrom(addr,n)!=n)return false;
        for(unsigned i=0;i<n;++i)dst[i]=Wire.read();
        return true;
    }
    bool write(uint16_t reg,uint8_t v){
        Wire.beginTransmission(addr);Wire.write(uint8_t(reg>>8));Wire.write(uint8_t(reg));Wire.write(v);
        return Wire.endTransmission()==0;
    }
public:
    bool begin(){
        static_cast<TouchReport&>(*this)={};w=h=0;
        gpio_hold_dis(GPIO_NUM_9);pinMode(Reset,OUTPUT);digitalWrite(Reset,LOW);pinMode(Irq,OUTPUT);digitalWrite(Irq,LOW);
        delay(12);digitalWrite(Reset,HIGH);delay(50);pinMode(Irq,INPUT);delay(20);
        for(uint8_t a:{0x5d,0x14}){uint8_t id[10];addr=a;
            if(!read(0x8140,id,sizeof(id)) || memcmp(id,"911",3))continue;
            w=id[6]|unsigned(id[7])<<8;h=id[8]|unsigned(id[9])<<8;
            if(w<2 || h<2 || w>4096 || h>4096){w=h=0;continue;}
            write(0x814e,0);Serial.printf("TOUCH GT911 %02x extent=%ux%u\n",addr,w,h);return true;
        }
        Serial.println("TOUCH unavailable; S3 active");return false;
    }
    Event poll(Contacts& c){
        if(!w)return None;
        uint8_t status;if(!read(0x814e,&status,1))return Cancel;
        if(!(status&0x80))return None;
        unsigned n=status&15;uint8_t b[16];
        if(!(status&0x10) && n && n<=2 && !read(0x814f,b,8*n))return Cancel;
        if(!write(0x814e,0))return Cancel;
        auto event=decode(status);if(event!=Down)return event;c.n=n;
        for(unsigned i=0;i<n;++i){auto q=b+8*i;c.id[i]=q[0]&15;
            c.p[i]=portraitPoint(q[1]|unsigned(q[2])<<8,q[3]|unsigned(q[4])<<8,w,h);
            if(c.p[i].x<0)return Cancel;}
        return n==2 && c.id[0]==c.id[1]?Cancel:Down;
    }
    void sleep(){digitalWrite(Reset,LOW);gpio_hold_en(GPIO_NUM_9);}
};
inline unsigned readLight(){
    nvs_handle_t n;uint8_t level=0;
    if(nvs_open("atlas_prefs",NVS_READONLY,&n)==ESP_OK){if(nvs_get_u8(n,"light",&level)!=ESP_OK)level=0;nvs_close(n);}
    return level;
}
inline bool saveLight(unsigned level){
    nvs_handle_t n;if(nvs_open("atlas_prefs",NVS_READWRITE,&n)!=ESP_OK)return false;
    bool ok=nvs_set_u8(n,"light",uint8_t(level))==ESP_OK && nvs_commit(n)==ESP_OK;nvs_close(n);
    if(!ok)Serial.println("LIGHT save failed");
    return ok;
}
}
