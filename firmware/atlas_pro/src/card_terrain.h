// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_probe.h"
#include "card_schedule.h"
#include "fast_atlas.h"
#include "regional_relief.h"
#include "card_tracks.h"
#include "next_camera.h"
#include <atomic>
#include "atlas_cache.h"
#ifdef H752_SD_FAST
#include "packed_times.h"
#include "paint_tiles.h"
#endif
#include <mbedtls/sha256.h>
namespace badge::card {
// One task owns SPI. Resolve logical reads from RAM first. Mount at most once per operation,
// validate the edition again on a miss, then close before the recorder can use the card.
class TerrainCard {
    static constexpr int CS=12,Lora=46;
    BYTE raw=0xff,proxy=0xff;bool bus=false,tried=false,attempted=false,failed=false;
    char drive[4]={'0',':','/',0};FATFS fs{};
    struct Cursor {FIL f{};TerrainCard* card=nullptr;bool open=false;ObjectRef ref{};};
    Cursor cursors[7]; // four region files, continental relief, scenery, railway
    TerrainRef refs{};MapBuf<FatCache> fat;AtlasCache cache;
    RegionalRelief regions;
    // Keep the manual zoom vectors, shoreline masks and label candidates
    // with the exact transform that produced each unlabelled ink plane.
    struct Sheet {
        CardTracks rails;CardScenery overlay;MapBuf<uint8_t> underlay;
        Page saved{};SheetStats stats{};bool reusable=false;
    } current,next;
    bool preparing=false;
    std::atomic<bool> cancel{false};
    Sheet& target(){return preparing?next:current;}
    bool cancelled()const{return preparing && cancel.load();}
    bool sameCamera(const Page& p)const{
        return known && !preparing && current.reusable && sameTransform(current.saved,p);
    }
    uint32_t lastTry=0,ioMs=0,reads=0,bytes=0,sceneryLimit=0,hitStart=0;
    // Only the read-only atlas uses the faster bus. Keep the ride writer at 4 MHz.
    static constexpr unsigned Slow=4000000;
    unsigned slices=0,readHz=20000000;
    void close(Cursor& c){if(c.open){f_close(&c.f);c.open=false;}}
#ifdef H752_SD_FAST
    PackedTimes packed;
    PaintTiles paint;
    Cursor paintOrTimes{},motion{};
    static bool fastRead(const void* ptr,size_t at,void* out,size_t n){
        auto& c=*(Cursor*)ptr;
        auto& card=*c.card;
        UINT got=0;
        bool ok=f_lseek(&c.f,at)==FR_OK && f_tell(&c.f)==at && f_read(&c.f,out,n,&got)==FR_OK && got==n;
        ++card.reads;card.bytes+=got;
        return ok;
    }
    MapBytes fastFile(const ObjectRef& ref,const char* extension,Cursor& extra){
#ifdef H752_ATLAS_PROFILE
        if(!profileExtras)return {};
#endif
        if(extra.open && strcmp(extra.ref.hash,ref.hash))close(extra);
        if(!extra.open){
            char path[110];
            const char* dir="FIELDATLAS/fast";
#ifdef H752_PACK_TRIAL
            if(&extra==&motion && probeDir){
                if(!*probeDir)return {};
                dir=probeDir;
            }
#endif
            snprintf(path,sizeof(path),"%s%s/%s.%s",drive,dir,ref.hash,extension);
            if(f_open(&extra.f,path,FA_READ)!=FR_OK)return {};
            extra.open=true;extra.ref=ref;extra.card=this;
        }
        return {&extra,f_size(&extra.f),fastRead};
    }
#endif
    void unmount(){
#ifdef H752_SD_FAST
        close(paintOrTimes);close(motion);
#endif
        for(auto& c:cursors)close(c);
        if(proxy!=0xff){f_mount(nullptr,drive,0);ff_diskio_unregister(proxy);proxy=0xff;}
        ReadWindow::self().fat=nullptr;
    }
    void release(){
        unmount();if(raw!=0xff){sdcard_uninit(raw);raw=0xff;}
        if(bus){digitalWrite(CS,HIGH);digitalWrite(Lora,HIGH);SPI.end();bus=false;}
    }
    static bool verify(const char* body,size_t n,const char* hex){
        uint8_t hash[32];const char digits[]="0123456789abcdef";
        if(mbedtls_sha256_ret((const uint8_t*)body,n,hash,0))return false;
        for(int i=0;i<32;++i)if(hex[2*i]!=digits[hash[i]>>4] || hex[2*i+1]!=digits[hash[i]&15])return false;
        return true;
    }
    bool slot(int i,TerrainRef& r){
        char path[48];snprintf(path,sizeof(path),"%sFIELDATLAS/edition%d.json",drive,i);
        auto& f=cursors[0].f;if(f_open(&f,path,FA_READ)!=FR_OK)return false;
        size_t n=f_size(&f);MapBuf<char> text;UINT got=0;if(n>0 && n<=16384)text.reset((char*)ps_malloc(n));
        bool ok=text && f_read(&f,text.get(),n,&got)==FR_OK && got==n && terrainRef(text.get(),n,verify,r);f_close(&f);return ok;
    }
    void object(char (&path)[110],const ObjectRef& r){snprintf(path,sizeof(path),"%sFIELDATLAS/objects/%.2s/%s.bin",drive,r.hash,r.hash);}
    bool mount(const Volume& v){
        proxy=readDrive(raw,v,16384,2400);if(proxy==0xff)return false;drive[0]=char('0'+proxy);
        if(f_mount(&fs,drive,1)!=FR_OK)return false;
        if(!fat){auto p=ps_malloc(sizeof(FatCache));if(p)fat.reset(new(p) FatCache);}
        if(fat){fat->mount(fs.fatbase,fs.fsize);ReadWindow::self().fat=fat.get();}
        TerrainRef slots[2];slot(0,slots[0]);slot(1,slots[1]);
        if(slots[0].gen<slots[1].gen)std::swap(slots[0],slots[1]);
        for(auto& r:slots)if(r.gen){
            // A remount must supply the same canonical manifest as the cached headers.
            if(known && strcmp(refs.digest,r.digest))continue;
            if(!known){
                char path[110];object(path,r);auto& f=cursors[0].f;
                if(f_open(&f,path,FA_READ)!=FR_OK)continue;
                bool valid=f_size(&f)==r.bytes;f_close(&f);if(!valid)continue;
                refs=r;
            }
            return true;
        }
        return false;
    }
    bool connect(){
        if(failed)return false;
        if(bus)return true;
        auto now=millis();if(!known && tried && now-lastTry<120000)return false;
        tried=true;lastTry=now;++starts;
        digitalWrite(Lora,HIGH);pinMode(Lora,OUTPUT);digitalWrite(CS,HIGH);pinMode(CS,OUTPUT);SPI.begin(14,21,13);bus=true;
        raw=sdcard_init(CS,&SPI,readHz);
        if(raw!=0xff && !(disk_initialize(raw)&(STA_NOINIT|STA_NODISK))){uint32_t sectors=sdcard_num_sectors(raw);
            auto layout=inspect(sectors,[&](uint32_t i,uint8_t* buf){return i<sectors && disk_read(raw,buf,i,1)==RES_OK;});
            for(unsigned i=0;i<layout.n;++i){if(layout.volumes[i].fs==Fs::Fat && mount(layout.volumes[i])){
                ioMs=millis()-now;return true;}unmount();}}
        ioMs=millis()-now;failed=true;Serial.println("SDTERRAIN state=flash");return false;
    }
    uint32_t served=0;
    bool stopped=false;
    bool read(Cursor& c,size_t at,void* out,size_t n){
        // Yield between complete reads, including PSRAM hits. The callback
        // must never start another card operation. A pause is not an IO fault.
        if(service && !stopped && millis()-served>=8){
            stopped=!service();
            served=millis();
        }
        if(stopped)return false;
#ifdef H752_PACK_TRIAL
        if(recordPage && &c==&cursors[3] && n==4096 && !(at%4096))
            for(unsigned k=0;k<RideRefs::Tables;++k)
                if(!strcmp(c.ref.hash,refs.ride.motion[k].hash))recordPage(k,at/4096);
#endif
        if(failed || ioMs>=4500 || cancelled())return false;
        return cache.get(c.ref,at,out,n,[&](){
            // Busy departure boards span multiple bounded transactions.
            // Close between reads and require the same edition on remount.
            if(slices && bus && (bytes>=1024*1024 || ioMs>=1600 || ReadWindow::self().reads>=8192)){
                --slices;release();activeMs+=millis()-lastTry;readBytes+=bytes;
                ioMs=reads=bytes=0;
                delay(1);
            }
            if(!connect() || ioMs>=4500)return false;
            uint32_t t=millis();ReadWindow::self().started=t;UINT got=0;
#ifdef H752_SD_FAST
            if(packed.get(refs.ride,c.ref,at,out,n,[&](bool moving){return fastFile(c.ref,"lz4",moving?motion:paintOrTimes);})){
#ifdef H752_PACK_TRIAL
                if(&c==&cursors[3])++motionHits;
#endif
                ioMs+=millis()-t;return true;
            }
#endif
            if(!c.open){char path[110];object(path,c.ref);c.open=f_open(&c.f,path,FA_READ)==FR_OK;}
            bool ok=c.open && f_size(&c.f)==c.ref.bytes && f_lseek(&c.f,at)==FR_OK && f_tell(&c.f)==at &&
                f_read(&c.f,out,n,&got)==FR_OK && got==n;
            ioMs+=millis()-t;failed=!ok;++reads;bytes+=got;return ok;
        });
    }
    static bool get(const void* ptr,size_t at,void* out,size_t n){auto& c=*(Cursor*)ptr;return c.card->read(c,at,out,n);}
    MapBytes file(unsigned slot,const ObjectRef& ref){
        auto& c=cursors[slot];close(c);c.card=this;c.ref=ref;return {&c,ref.bytes,get};
    }
    static bool acquire(void* self,unsigned which,const uint8_t* hash,unsigned size,MapBytes& out){
        auto& m=*(TerrainCard*)self;if(which>=4 || m.failed || m.ioMs>=4500)return false;
        ObjectRef r;r.bytes=size;const char* hex="0123456789abcdef";
        for(int i=0;i<32;++i){r.hash[2*i]=hex[hash[i]>>4];r.hash[2*i+1]=hex[hash[i]&15];}
        out=m.file(which,r);return true;
    }
public:
    bool closed()const{return !bus && !preparing && raw==0xff && proxy==0xff;}
#ifdef H752_MOTION_BUILD
    // Keep the 20 MHz reads on the write-protected disk. Skip the page
    // cache: source and verification passes must see bytes on the card.
    template<class Read> bool packRead(Read read){
        if(!known || !closed())return false;
        beginFrame();bool ok=connect() && read(drive);
        release();return ok;
    }
    void newPack(){packed.clear();}
#endif
#ifdef H752_ATLAS_PROFILE
    bool profileExtras=true;
    const CardTracks& profileTracks()const{return current.rails;}
    void profileClock(unsigned hz){if(!bus){readHz=hz;tried=false;}}
    // Use the atlas' sector-limited read-only drive. The log writer stays unmounted.
    template<class Read> bool profileRide(uint32_t folder,uint32_t segment,Read read){
        if(!folder || !segment || bus || preparing)return false;
        beginFrame();bool ok=false;auto start=millis();
        if(connect()){
            char path[48];snprintf(path,sizeof(path),"%sFIELDLOG/%08lX/%08lX.RID",drive,
                (unsigned long)folder,(unsigned long)segment);
            FIL f{};
            if(f_open(&f,path,FA_READ)==FR_OK){
                ok=read(f);
                if(f_close(&f)!=FR_OK)ok=false;
            }
        }
        release();activeMs+=millis()-start;return ok;
    }
#endif
    ChartBounds bounds{};bool known=false,detailed=false;
    uint32_t starts=0,activeMs=0,readBytes=0;
    uint32_t hits()const{return cache.hits;}
    const char* timetableId()const{return known && (refs.ride.index.bytes==512 || refs.ride.index.bytes==1024)?refs.digest:nullptr;}
    bool canProbe(uint32_t now)const{return !known && (!tried || now-lastTry>=120000);}
#ifdef H752_PACK_TRIAL
    const char* probeDir=nullptr;
    unsigned motionHits=0;
    void (*recordPage)(unsigned,uint32_t)=nullptr;
#endif
    bool (*service)()=nullptr;
    void beginFrame(){service=nullptr;stopped=false;served=millis();attempted=failed=false;ioMs=reads=bytes=slices=0;hitStart=cache.hits;}
    void beginBoard(){beginFrame();slices=24;}
    bool open(Terrain& terrain){
        if(terrain.europe.active())return true;
        if(attempted)return false;
        attempted=true;if(!known && !connect())return false;
        if(!terrain.europe.open(file(4,refs))){failed=true;return false;}
        known=true;terrain.europe.bounds(bounds.west,bounds.south,bounds.east,bounds.north);
        detailed=refs.regions.bytes==4096 && regions.open(file(0,refs.regions),this,acquire,verify,refs.regions.hash);
        if(detailed){terrain.regional=&regions;terrain.regionHeight=[](Terrain& d,int x,int y){return d.regional->load(x,y,d.grid);};}
        return true;
    }
    RideFiles rideFiles(){
        return {&refs.ride,this,[](void* ctx,unsigned slot,const ObjectRef& ref,MapBytes& out){
            if(slot>=4 || !ref.bytes)return false;
            out=((TerrainCard*)ctx)->file(slot,ref);return true;
        },verify,&stopped};
    }
    CardScenery* scenery(const Page& p){
        target().reusable=false;auto& overlay=target().overlay;
        if(!known || !refs.scenery.bytes || failed || ioMs>=3500 || cancelled())return nullptr;
        if(p.scale>850){
            auto part=quickLayer("SEA1",refs.scenery);
            return part.p && overlay.prepare<SheetInk>({part.p,part.len},p,true)?&overlay:nullptr;
        }
        sceneryLimit=std::min(3500u,ioMs+1300u);
        auto f=file(5,refs.scenery);
        f.reader=[](const void* ctx,size_t at,void* out,size_t n){auto& m=*((Cursor*)ctx)->card;return m.ioMs<m.sceneryLimit && get(ctx,at,out,n);};
        bool ok=overlay.prepare<SheetInk>(f,p);
        Serial.printf("SDSCENERY tiles=%u bytes=%u complete=%u\n",overlay.tiles,overlay.bytes,unsigned(ok));return ok?&overlay:nullptr;
    }
    MapBytes trackFile(){return known && refs.track.bytes?file(6,refs.track):MapBytes{};}
    bool preview(const ScrollSheet& sheet,CardInk& ink,const Page& p,int rows,bool spare=true)const{
        return current.rails.preview(sheet,ink,p,rows,spare);
    }
    unsigned paintRails(CardInk& ink,const Page& p,bool capture=false){
        if(!known || !refs.track.bytes || failed || ioMs>=4500 || cancelled())return 0;
        auto f=trackFile();auto rd=[&](uint32_t page,uint8_t* out){return page<f.len/4096 && f.get(page*4096,out,4096);};
        auto lines=p.scale>=CardTracks::RegionalAt?quickLayer("RLS1",refs.track):Part{};
        target().reusable=false;auto& rails=target().rails;unsigned n=rails.draw(ink,p,f.len,rd,capture,lines);
        Serial.printf("SDTRACK level=%d pages=%u records=%u strokes=%u crc=%08x\n",
            rails.level,rails.pages,n,rails.strokes(),n?unsigned(rails.checksum()):0);return n;
    }
    // All layers belong to one card edition, including at a former field site.
    SheetStats draw(Terrain& dem,CardInk& c,const Page& p,bool detached,const ServiceLabels& service={},bool fast=false){
        SheetInk ink{c};SheetStats out{};CardScenery* layer=nullptr;
        auto& dst=target();auto& underlay=dst.underlay;
        bool chart=!fast && !dem.core.count() && !dem.detail.count();
#ifdef H752_ATLAS_PROFILE
        uint32_t t0=micros(),t1=t0,t2=t0;bool reused=chart && sameCamera(p);
#endif
        if(chart && sameCamera(p)){
            memcpy(c.fb,underlay.get(),field::Plane);out=dst.stats;layer=&dst.overlay;
        }else{
            c.clear();
            if(!fast){dst.rails.forget();dst.reusable=false;}
        }
        if(chart && !layer && open(dem)){
            if(p.scale<=85){
                float rx=p.scale*(270*std::abs(p.uy)+MapRows*.5f*std::abs(p.ux));
                float ry=p.scale*(270*std::abs(p.ux)+MapRows*.5f*std::abs(p.uy));
#ifdef H752_SD_FAST
                auto shade=[&](int x,int y)->const uint8_t*{
                    if(!detailed || failed || ioMs>=4500 || cancelled())return nullptr;
                    uint32_t start=0;bool used=false;
                    auto tile=paint.get(cache,refs,x,y,[&](){
                        if(!connect() || ioMs>=4500)return MapBytes{};
                        if(!used){used=true;start=millis();ReadWindow::self().started=start;}
                        return fastFile(refs.regions,"p96",paintOrTimes);
                    });
                    if(used)ioMs+=millis()-start;
                    return tile;
                };
                out.contours=drawGround(dem,ink,p,rx,ry,out.tiles,nullptr,shade);
#else
                out.contours=drawGround(dem,ink,p,rx,ry,out.tiles);
#endif
            }
#ifdef H752_ATLAS_PROFILE
            t1=micros();
#endif
            layer=scenery(p);
            if(layer)out.water=layer->paint(ink,p,p.scale>85);
#ifdef H752_ATLAS_PROFILE
            t2=micros();
#endif
            out.lines=paintRails(c,p,true);
            if(!failed && out.lines && layer && (p.scale>85 || out.tiles)){
                if(!underlay)underlay.reset((uint8_t*)ps_malloc(field::Plane));
                if(underlay){
                    if(c.fb!=underlay.get())memcpy(underlay.get(),c.fb,field::Plane);
                    dst.saved=p;dst.stats=out;dst.reusable=!cancelled();
                }
            }
        }
#ifdef H752_ATLAS_PROFILE
        uint32_t t3=micros();
#endif
        if(preparing)return out;
        sheetLabels([&](auto label){
            service.visit(label);
            if(layer)layer->labels(p,label);
        },c,p,detached,out,[&](unsigned,HitRect r,HitRect,const char*){
            if(service.protect)service.protect->add(r);
        },true,service.marker,service.header,service.bottom);
        if(detached)ink.locator();
        scaleNorth(c,p);
#ifdef H752_ATLAS_PROFILE
        if(!fast)Serial.printf("PERF chart cached=%u relief=%u scenery=%u rails=%u labels=%u\n",
            reused,t1-t0,t2-t1,t3-t2,unsigned(micros()-t3));
#endif
        return out;
    }
    bool beginNext(Terrain& dem,const Page& displayed){
        if(!sameCamera(displayed))return false;
        next.reusable=false;cancel.store(false);
        if(!next.underlay)next.underlay.reset((uint8_t*)ps_malloc(field::Plane));
        if(!next.underlay)return false;
        beginFrame();
        if(open(dem))return true;
        finish(dem);return false;
    }
    // Called with exclusive card ownership, between beginNext and finish.
    void prepare(Terrain& dem,const Page& p){
        preparing=true;
        CardInk ink{next.underlay.get(),{}};
        draw(dem,ink,p,false);
        preparing=false;
    }
    void cancelNext(){cancel.store(true);}
    bool prepared(const Page& p)const{
        return known && next.reusable && !cancel.load() && sameTransform(next.saved,p);
    }
    bool promote(const Page& p){
        if(!prepared(p))return false;
        std::swap(current,next);next.reusable=false;return true;
    }
    void discardNext(){next=Sheet{};}
    void invalidate(){
        cache.clear();current.reusable=false;discardNext();
#ifdef H752_SD_FAST
        packed.clear();paint.clear();
#endif
    }
    void finish(Terrain& terrain){
        service=nullptr;
        terrain.openEurope=nullptr;terrain.regional=nullptr;terrain.regionHeight=nullptr;
        if(terrain.europe.active()){terrain.europe.remove();regions.remove();}
        if(bus || cache.hits!=hitStart){
            Serial.printf("SDTERRAIN generation=%u lookups=%u bytes=%u sectors=%u io_ms=%u blocked=%u io_ok=%u detail=%u fat_hits=%u hits=%u mounts=%u\n",
                refs.gen,reads,bytes,bus?ReadWindow::self().reads:0,ioMs,bus?ReadWindow::self().blocked:0,unsigned(!failed && ioMs<4500),unsigned(detailed),
                bus && fat?unsigned(fat->hits):0,cache.hits-hitStart,unsigned(bus));
        }
        if(bus){release();activeMs+=millis()-lastTry;readBytes+=bytes;}
        if(failed){
            invalidate();known=detailed=false;bounds={};lastTry=millis();
            if(readHz!=Slow){readHz=Slow;tried=false;Serial.println("SDTERRAIN retry_mhz=4");}
        }
    }
};
}
