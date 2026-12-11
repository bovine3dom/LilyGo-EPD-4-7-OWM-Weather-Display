// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_probe.h"
#include "card_edition.h"
#include "elevation.h"
#include "map_camera.h"
#include <mbedtls/sha256.h>
namespace badge::card {
// This session owns the shared SPI bus only during a finished basemap redraw. The marker uses the framebuffer.
class TerrainCard {
    BYTE raw=0xff,proxy=0xff;bool bus=false,front=false,data=false,tried=false,attempted=false,failed=false;
    char drive[4]={'0',':','/',0};FATFS fs{};FIL a{},b{};uint32_t cut=0,gen=0,lastTry=0,ioMs=0,reads=0,bytes=0;
    static constexpr int CS=12,Lora=46;
    void closeFiles(){if(data)f_close(&b);if(front)f_close(&a);front=data=false;}
    void unmount(){closeFiles();if(proxy!=0xff){f_mount(nullptr,drive,0);ff_diskio_unregister(proxy);proxy=0xff;}}
    void release(){unmount();if(raw!=0xff){sdcard_uninit(raw);raw=0xff;}
        if(bus){digitalWrite(CS,HIGH);digitalWrite(Lora,HIGH);SPI.end();bus=false;}}
    static bool verify(const char* body,size_t n,const char* hex){uint8_t hash[32];const char digits[]="0123456789abcdef";
        if(mbedtls_sha256_ret((const uint8_t*)body,n,hash,0))return false;
        for(int i=0;i<32;++i)if(hex[2*i]!=digits[hash[i]>>4] || hex[2*i+1]!=digits[hash[i]&15])return false;
        return true;}
    bool slot(int i,TerrainRef& r){char path[48];snprintf(path,sizeof(path),"%sFIELDATLAS/edition%d.json",drive,i);
        if(f_open(&a,path,FA_READ)!=FR_OK)return false;
        size_t n=f_size(&a);MapBuf<char> text;UINT got=0;if(n>0 && n<=16384)text.reset((char*)ps_malloc(n));
        bool ok=text && f_read(&a,text.get(),n,&got)==FR_OK && got==n && terrainRef(text.get(),n,verify,r);f_close(&a);return ok;}
    static bool get(const void* ptr,size_t at,void* out,size_t n){auto& c=*static_cast<TerrainCard*>(const_cast<void*>(ptr));
        if(c.failed || c.ioMs>=4500 || n>40000)return false;
        uint32_t t=millis();ReadWindow::self().started=t;FIL* f=c.data && at>=c.cut?&c.b:&c.a;UINT got=0;
        bool ok=f_lseek(f,at)==FR_OK && f_tell(f)==at && f_read(f,out,n,&got)==FR_OK && got==n;
        c.ioMs+=millis()-t;c.failed=!ok;++c.reads;c.bytes+=got;return ok;}
    bool mount(const Volume& v,Terrain& terrain){
        proxy=readDrive(raw,v,16384,2400);if(proxy==0xff)return false;drive[0]=char('0'+proxy);
        if(f_mount(&fs,drive,1)!=FR_OK)return false;
        TerrainRef refs[2];slot(0,refs[0]);slot(1,refs[1]);if(refs[0].gen<refs[1].gen)std::swap(refs[0],refs[1]);
        for(auto& r:refs){if(!r.gen)continue;
            char path[110];snprintf(path,sizeof(path),"%sFIELDATLAS/objects/%.2s/%s.bin",drive,r.hash,r.hash);
            front=f_open(&a,path,FA_READ)==FR_OK;
            if(front && f_size(&a)==r.bytes){failed=false;cut=r.bytes;
                if(terrain.europe.open({this,r.bytes,get})){
                    // Index and payload have separate cursors. FAT can advance each cursor along its cluster chain.
                    data=f_open(&b,path,FA_READ)==FR_OK;if(data){cut=terrain.europe.payloadOffset();gen=r.gen;
                        terrain.europe.bounds(bounds.west,bounds.south,bounds.east,bounds.north);return true;}
                    terrain.europe.remove();}}
            closeFiles();}
        return false;
    }
public:
    ChartBounds bounds{};bool known=false;
    bool open(Terrain& terrain){
        if(terrain.europe.active())return true;
        auto now=millis();if(attempted || (!known && tried && now-lastTry<120000))return false;
        attempted=tried=true;lastTry=now;ioMs=reads=bytes=0;failed=false;gen=0;
        digitalWrite(Lora,HIGH);pinMode(Lora,OUTPUT);digitalWrite(CS,HIGH);pinMode(CS,OUTPUT);SPI.begin(14,21,13);bus=true;
        raw=sdcard_init(CS,&SPI,4000000);
        if(raw!=0xff && !(disk_initialize(raw)&(STA_NOINIT|STA_NODISK))){uint32_t sectors=sdcard_num_sectors(raw);
            auto layout=inspect(sectors,[&](uint32_t i,uint8_t* buf){return i<sectors && disk_read(raw,buf,i,1)==RES_OK;});
            for(unsigned i=0;i<layout.n;++i){if(layout.volumes[i].fs==Fs::Fat && mount(layout.volumes[i],terrain)){
                known=true;ioMs=millis()-now;return true;}unmount();}}
        release();known=false;bounds={};Serial.println("SDTERRAIN state=flash");return false;
    }
    void beginFrame(){attempted=false;}
    void finish(Terrain& terrain){terrain.openEurope=nullptr;if(!terrain.europe.active())return;
        Serial.printf("SDTERRAIN generation=%u lookups=%u bytes=%u sectors=%u io_ms=%u blocked=%u io_ok=%u\n",
            gen,reads,bytes,ReadWindow::self().reads,ioMs,ReadWindow::self().blocked,unsigned(!failed && ioMs<4500));
        terrain.europe.remove();release();if(failed || ioMs>=4500){known=false;bounds={};lastTry=millis();}}
};
}
