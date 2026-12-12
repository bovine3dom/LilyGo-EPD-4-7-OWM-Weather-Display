// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_layout.h"
#include "fat_cache.h"
#include <Arduino.h>
#include <SPI.h>
#include <sd_diskio.h>
#include <ff.h>
#include <diskio_impl.h>
namespace badge::card {
// FatFs sees a separate, bounded, write-protected disk. Only this read callback reaches the physical card.
struct ReadWindow {
    uint8_t raw=0xff;uint32_t base=0,count=0,reads=0,blocked=0,started=0,limit=256,ms=1800;
    FatCache* fat=nullptr;
    static ReadWindow& self(){static ReadWindow w;return w;}
    static DSTATUS status(BYTE){return STA_PROTECT;}
    static DRESULT read(BYTE,BYTE* dst,uint32_t at,unsigned n){auto& w=self();
        if(!n || n>256 || n>w.limit || w.reads>w.limit-n || !span(at,n,w.count) || millis()-w.started>w.ms)return RES_ERROR;
        auto fetch=[&](){w.reads+=n;return disk_read(w.raw,dst,w.base+at,n)==RES_OK;};
        return (w.fat?w.fat->get(at,n,dst,fetch):fetch())?RES_OK:RES_ERROR;}
    static DRESULT reject(BYTE,const BYTE*,uint32_t,unsigned){++self().blocked;return RES_WRPRT;}
    static DRESULT info(BYTE,BYTE op,void* p){switch(op){case CTRL_SYNC:return RES_OK;
        case GET_SECTOR_COUNT:if(!p)break;*(DWORD*)p=self().count;return RES_OK;
        case GET_SECTOR_SIZE:if(!p)break;*(WORD*)p=512;return RES_OK;
        case GET_BLOCK_SIZE:if(!p)break;*(DWORD*)p=1;return RES_OK;
        default:++self().blocked;return RES_WRPRT;}return RES_PARERR;}
};
inline BYTE readDrive(uint8_t raw,const Volume& volume,uint32_t limit=256,uint32_t ms=1800){
    BYTE proxy=0xff;if(ff_diskio_get_drive(&proxy)!=ESP_OK || proxy==raw || proxy>=FF_VOLUMES)return 0xff;
#if FF_MULTI_PARTITION
    if(VolToPart[proxy].pd!=proxy || VolToPart[proxy].pt)return 0xff;
#endif
    ReadWindow::self()={raw,volume.start,volume.sectors,0,0,uint32_t(millis()),limit,ms};
    static const ff_diskio_impl_t ro={ReadWindow::status,ReadWindow::status,ReadWindow::read,ReadWindow::reject,ReadWindow::info};
    ff_diskio_register(proxy,&ro);return proxy;
}
inline void checkRoot(uint8_t raw,const Volume& volume){
    BYTE proxy=readDrive(raw,volume);if(proxy==0xff){Serial.println("SDROOT status=no-free-reader");return;}
    auto& w=ReadWindow::self();
    char path[]={char('0'+proxy),':','/',0};FATFS fs{};FF_DIR dir{};FILINFO entry{};
    FRESULT mount=f_mount(&fs,path,1);int opened=-1,scanned=-1,closed=-1;
    if(mount==FR_OK){opened=f_opendir(&dir,path);if(opened==FR_OK){scanned=f_readdir(&dir,&entry);closed=f_closedir(&dir);}}
    unsigned type=fs.fs_type;f_mount(nullptr,path,0);ff_diskio_unregister(proxy);
    const char* names[]={"unknown","FAT12","FAT16","FAT32","exFAT"};
    Serial.printf("SDROOT fs=%s mount=%d open=%d read=%d close=%d sectors_read=%u blocked=%u\n",type<5?names[type]:"unknown",int(mount),opened,scanned,closed,w.reads,w.blocked);
}
inline void probe(){
    constexpr int cs=12,loraCs=46;uint32_t start=millis();digitalWrite(loraCs,HIGH);pinMode(loraCs,OUTPUT);digitalWrite(cs,HIGH);pinMode(cs,OUTPUT);
    SPI.begin(14,21,13);auto raw=sdcard_init(cs,&SPI,4000000);auto status=raw==0xff?STA_NOINIT:disk_initialize(raw);
    if(status&(STA_NOINIT|STA_NODISK))Serial.printf("SDCHECK state=no-response disk_status=%u\n",unsigned(status));
    else{uint32_t sectors=sdcard_num_sectors(raw);auto type=sdcard_type(raw);const char* types[]={"none","MMC","SD","SDHC/SDXC","unknown"};
        auto layout=inspect(sectors,[&](uint32_t n,uint8_t* b){return n<sectors && disk_read(raw,b,n,1)==RES_OK;});
        Serial.printf("SDCHECK state=identified type=%s sectors=%u sector_bytes=512 sector0_read=%u partition_table=%s volumes=%u\n",unsigned(type)<5?types[type]:"unknown",sectors,unsigned(layout.sector0),layout.table,layout.n);
        for(unsigned i=0;i<layout.n;++i){auto& v=layout.volumes[i];Serial.printf("SDVOLUME index=%u start=%u sectors=%u fs=%s raw_root_read=%u\n",i,v.start,v.sectors,name(v.fs),unsigned(v.rootSectorRead));if(v.fs==Fs::Fat)checkRoot(raw,v);}
    }
    if(raw!=0xff)sdcard_uninit(raw);
    digitalWrite(cs,HIGH);digitalWrite(loraCs,HIGH);SPI.end();
    Serial.printf("SDCHECK done ms=%lu mode=read-only\n",(unsigned long)(millis()-start));
}
}
