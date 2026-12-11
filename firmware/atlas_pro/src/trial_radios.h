// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>
#include <SPI.h>
#include <RadioLib.h>
#include <SD.h>
#include <sd_diskio.h>
#include <ff.h> // IDF prefixes the disk entry points in ffconf.h
#include <diskio_impl.h>
#include <esp_wifi.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_bt.h>
#include <atomic>
#include "battery_trial.h"
namespace badge::trial {
// Only command-complete events are consumed. Discard all advertisements and received frames.
inline std::atomic<uint32_t> ack{0};
inline int hciEvent(uint8_t* d,uint16_t n){
    if(n>=7 && d[0]==4 && d[1]==0x0e)ack.store(0x1000000u|(uint32_t(d[5])<<16)|(uint32_t(d[4])<<8)|d[6]);
    return 0;
}
inline void hciReady(){}
inline bool command(uint8_t* packet,unsigned len){
    uint32_t t=millis();while(!esp_vhci_host_check_send_available()){if(millis()-t>1000)return false;delay(1);}
    ack.store(0);esp_vhci_host_send_packet(packet,len);
    uint32_t expect=0x1000000u|(uint32_t(packet[2])<<16)|(uint32_t(packet[1])<<8);
    do{auto v=ack.load();if((v&0xffffff00)==expect)return (v&255)==0;delay(1);}while(millis()-t<1500);
    return false;
}
struct Peripherals {
    static constexpr int SdCs=12,LoraCs=46;
    bool wifi=false,wifiLoop=false,bt=false,bus=false,lora=false,slow=false;unsigned cpu=0;uint8_t card=0xff;
    int reference=INT16_MIN;uint32_t sectors=0,lastRead=UINT32_MAX;alignas(4) uint8_t block[4096];
    Module module{LoraCs,10,1,47,SPI};SX1262 sx{&module};
    static void deselect(){pinMode(SdCs,OUTPUT);digitalWrite(SdCs,HIGH);pinMode(LoraCs,OUTPUT);digitalWrite(LoraCs,HIGH);}
    // Release lines to the unpowered radio. Select both devices high before the shared supply comes up.
    static void releasePins(){for(int p:{14,21,13,1,10,47,LoraCs})pinMode(p,INPUT);pinMode(SdCs,INPUT_PULLUP);}
    void spi(){deselect();SPI.begin(14,21,13);bus=true;}
    bool beginWifi(){
        auto e=esp_netif_init();if(e!=ESP_OK && e!=ESP_ERR_INVALID_STATE)return false;
        e=esp_event_loop_create_default();if(e!=ESP_OK && e!=ESP_ERR_INVALID_STATE)return false;wifiLoop=e==ESP_OK;
        wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();cfg.nvs_enable=0;
        if(esp_wifi_init(&cfg)!=ESP_OK)return false;wifi=true;bool listening=false;
        return esp_wifi_set_storage(WIFI_STORAGE_RAM)==ESP_OK && esp_wifi_set_mode(WIFI_MODE_NULL)==ESP_OK &&
            esp_wifi_start()==ESP_OK && esp_wifi_set_promiscuous(true)==ESP_OK &&
            esp_wifi_set_channel(1,WIFI_SECOND_CHAN_NONE)==ESP_OK && esp_wifi_get_promiscuous(&listening)==ESP_OK && listening;
    }
    bool beginBle(){
        esp_bt_controller_config_t cfg=BT_CONTROLLER_INIT_CONFIG_DEFAULT();
        if(esp_bt_controller_init(&cfg)!=ESP_OK)return false;bt=true;
        static const esp_vhci_host_callback_t cb{hciReady,hciEvent};
        if(esp_bt_controller_enable(ESP_BT_MODE_BLE)!=ESP_OK || esp_vhci_host_register_callback(&cb)!=ESP_OK)return false;
        // LE Set Scan Parameters: passive, 40 ms interval/window, public address, all peers.
        uint8_t reset[]={1,3,12,0},params[]={1,11,32,7,0,64,0,64,0,0,0},enable[]={1,12,32,2,1,0};
        return command(reset,sizeof(reset)) && command(params,sizeof(params)) && command(enable,sizeof(enable));
    }
    // Return a nonzero diagnostic for an unavailable optional load. Never send RF packets.
    int start(Load load){
        reference=INT16_MIN;
        if(load==Wifi)return beginWifi()?0:-101;
        if(load==Ble)return beginBle()?0:-102;
        if(load==Cpu80){cpu=getCpuFrequencyMhz();slow=true;return setCpuFrequencyMhz(80) && getCpuFrequencyMhz()==80?0:-103;}
        if(load==Receiver || load==Lora || load==SdIdle || load==SdRead){
            spi();delay(1500);auto err=sx.begin(868,125,9,7,RADIOLIB_SX126X_SYNC_WORD_PRIVATE,10,8,2.4);
            if(!err){lora=true;err=sx.setDio2AsRfSwitch(true);if(!err)err=load==Lora?sx.startReceive():sx.standby();}
            // The shared rail can power a GPS even if the optional SX1262 did not answer.
            reference=err;if(load==Receiver)return 0;if(load==Lora)return err; // a card can work with an empty radio socket
        }
        if(load==SdIdle || load==SdRead){
            card=sdcard_init(SdCs,&SPI,4000000);
            if(card==0xff || (disk_initialize(card)&(STA_NOINIT|STA_NODISK)))return -104;
            sectors=sdcard_num_sectors(card);lastRead=UINT32_MAX;return sectors>=16?0:-105;
        }
        return 0;
    }
    bool read(unsigned tick,uint32_t& count){
        if(tick==lastRead)return true;lastRead=tick;
        // Fixed 4 KiB seek/read at most ten times per second. No mount, format, write or file names.
        uint32_t page=(tick*251u)%std::min<uint32_t>(sectors/8,16384);
        if(disk_read(card,block,page*8,8)!=RES_OK)return false;++count;return true;
    }
    bool stop(){
        bool ok=true;
        if(wifi){esp_wifi_set_promiscuous(false);esp_wifi_stop();ok=esp_wifi_deinit()==ESP_OK;wifi=!ok;}
        if(wifiLoop && !wifi){auto e=esp_event_loop_delete_default();wifiLoop=e!=ESP_OK && e!=ESP_ERR_INVALID_STATE;ok&=!wifiLoop;}
        if(bt){if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_ENABLED)esp_bt_controller_disable();
            bool off=esp_bt_controller_deinit()==ESP_OK;bt=!off;ok&=off;}
        if(lora){ok&=sx.standby()==RADIOLIB_ERR_NONE;lora=false;}
        if(card!=0xff){ok&=sdcard_uninit(card)==0;card=0xff;}
        if(bus){deselect();SPI.end();releasePins();bus=false;}
        if(slow){ok&=setCpuFrequencyMhz(cpu);slow=false;}
        return ok;
    }
};
}
