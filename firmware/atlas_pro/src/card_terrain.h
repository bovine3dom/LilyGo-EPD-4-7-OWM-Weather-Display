// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_probe.h"
#include "card_edition.h"
#include "regional_relief.h"
#include "card_tracks.h"
#include <mbedtls/sha256.h>
namespace badge::card {
// This session owns the shared SPI bus only during a finished basemap redraw. The marker uses the framebuffer.
class TerrainCard {
    BYTE raw=0xff,proxy=0xff;bool bus=false,front=false,data=false,tried=false,attempted=false,failed=false;
    char drive[4]={'0',':','/',0};FATFS fs{};FIL a{},b{},track{};ObjectRef trackRef{},sceneryRef{};CardTracks rails;CardScenery overlay;RegionalRelief regions;
    struct Cursor {FIL f{};TerrainCard* card=nullptr;bool open=false;};Cursor cursors[4];
    uint32_t cut=0,gen=0,lastTry=0,ioMs=0,reads=0,bytes=0,sceneryLimit=0;
    static constexpr int CS=12,Lora=46;
    void closeFiles(){regions.remove();for(auto& c:cursors)if(c.open){f_close(&c.f);c.open=false;}if(data)f_close(&b);if(front)f_close(&a);front=data=false;}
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
    bool read(FIL& f,size_t at,void* out,size_t n){
        if(failed || ioMs>=4500 || n>60002)return false;
        uint32_t t=millis();ReadWindow::self().started=t;UINT got=0;
        bool ok=f_lseek(&f,at)==FR_OK && f_tell(&f)==at && f_read(&f,out,n,&got)==FR_OK && got==n;
        ioMs+=millis()-t;failed=!ok;++reads;bytes+=got;return ok;}
    static bool get(const void* ptr,size_t at,void* out,size_t n){auto& c=*static_cast<TerrainCard*>(const_cast<void*>(ptr));
        return c.read(c.data && at>=c.cut?c.b:c.a,at,out,n);}
    void object(char (&path)[110],const ObjectRef& r){snprintf(path,sizeof(path),"%sFIELDATLAS/objects/%.2s/%s.bin",drive,r.hash,r.hash);}
    static bool regionRead(const void* ptr,size_t at,void* out,size_t n){auto& c=*(Cursor*)ptr;return c.card->read(c.f,at,out,n);}
    static bool acquire(void* self,unsigned which,const uint8_t* hash,unsigned size,MapBytes& out){
        auto& m=*(TerrainCard*)self;if(which>=4 || m.failed || m.ioMs>=4500)return false;auto& c=m.cursors[which];
        if(c.open){f_close(&c.f);c.open=false;}ObjectRef r;r.bytes=size;const char* hex="0123456789abcdef";
        for(int i=0;i<32;++i){r.hash[2*i]=hex[hash[i]>>4];r.hash[2*i+1]=hex[hash[i]&15];}
        char path[110];m.object(path,r);if(f_open(&c.f,path,FA_READ)!=FR_OK)return false;
        if(f_size(&c.f)!=size){f_close(&c.f);return false;}c.card=&m;c.open=true;out={&c,size,regionRead};return true;}
    bool detail(const ObjectRef& ref,Terrain& terrain){
        if(ref.bytes!=4096)return false;
        char path[110];object(path,ref);auto& c=cursors[0];c.card=this;
        if(f_open(&c.f,path,FA_READ)!=FR_OK)return false;
        bool ok=f_size(&c.f)==4096 && regions.open({&c,4096,regionRead},this,acquire,verify,ref.hash);f_close(&c.f);
        if(ok){terrain.regional=&regions;terrain.regionHeight=[](Terrain& d,int x,int y){return d.regional->load(x,y,d.grid);};}return ok;}
    bool mount(const Volume& v,Terrain& terrain){
        proxy=readDrive(raw,v,16384,2400);if(proxy==0xff)return false;drive[0]=char('0'+proxy);
        if(f_mount(&fs,drive,1)!=FR_OK)return false;
        TerrainRef refs[2];slot(0,refs[0]);slot(1,refs[1]);if(refs[0].gen<refs[1].gen)std::swap(refs[0],refs[1]);
        for(auto& r:refs){if(!r.gen)continue;
            char path[110];object(path,r);
            front=f_open(&a,path,FA_READ)==FR_OK;
            if(front && f_size(&a)==r.bytes){failed=false;cut=r.bytes;
                if(terrain.europe.open({this,r.bytes,get})){
                    // Index and payload have separate cursors. FAT can advance each cursor along its cluster chain.
                    data=f_open(&b,path,FA_READ)==FR_OK;if(data){cut=terrain.europe.payloadOffset();gen=r.gen;trackRef=r.track;sceneryRef=r.scenery;detailed=detail(r.regions,terrain);
                        terrain.europe.bounds(bounds.west,bounds.south,bounds.east,bounds.north);return true;}
                    terrain.europe.remove();}}
            closeFiles();}
        return false;
    }
public:
    ChartBounds bounds{};bool known=false,detailed=false;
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
        release();known=detailed=false;bounds={};Serial.println("SDTERRAIN state=flash");return false;
    }
    CardScenery* scenery(const Page& p){
        if(!data || !sceneryRef.bytes || failed || ioMs>=3500)return nullptr;
        sceneryLimit=std::min(3500u,ioMs+1300u); // Keep time in this frame for the railway.
        char path[110];object(path,sceneryRef);if(f_open(&track,path,FA_READ)!=FR_OK)return nullptr;
        auto get=[](const void* ctx,size_t at,void* out,size_t n){auto& m=*(TerrainCard*)ctx;return m.ioMs<m.sceneryLimit && m.read(m.track,at,out,n);};
        bool ok=f_size(&track)==sceneryRef.bytes && overlay.prepare<SheetInk>({this,sceneryRef.bytes,get},p);f_close(&track);
        Serial.printf("SDSCENERY tiles=%u bytes=%u complete=%u\n",overlay.tiles,overlay.bytes,unsigned(ok));return ok?&overlay:nullptr;
    }
    unsigned paintRails(CardInk& ink,const Page& p){
        if(!data || !trackRef.bytes || failed || ioMs>=4500)return 0;
        char path[110];object(path,trackRef);if(f_open(&track,path,FA_READ)!=FR_OK)return 0;
        unsigned n=0;if(f_size(&track)==trackRef.bytes){auto rd=[&](uint32_t page,uint8_t* out){return page<trackRef.bytes/4096 && read(track,page*4096,out,4096);};
            n=rails.draw(ink,p,trackRef.bytes,rd);}f_close(&track);
        Serial.printf("SDTRACK level=%d pages=%u records=%u\n",rails.level,rails.pages,n);return n;
    }
    void beginFrame(){attempted=false;}
    void finish(Terrain& terrain){terrain.openEurope=nullptr;terrain.regional=nullptr;terrain.regionHeight=nullptr;if(!terrain.europe.active())return;
        Serial.printf("SDTERRAIN generation=%u lookups=%u bytes=%u sectors=%u io_ms=%u blocked=%u io_ok=%u detail=%u\n",
            gen,reads,bytes,ReadWindow::self().reads,ioMs,ReadWindow::self().blocked,unsigned(!failed && ioMs<4500),unsigned(detailed));
        terrain.europe.remove();release();if(failed || ioMs>=4500){known=detailed=false;bounds={};lastTry=millis();}}
};
}
