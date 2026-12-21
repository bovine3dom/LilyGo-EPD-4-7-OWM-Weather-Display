// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_volume.h"
#include "ride_flight.h"
#include <Arduino.h>
#include <SPI.h>
#include <sd_diskio.h>
#include <ff.h>
#include <diskio_impl.h>
namespace badge::card {
struct RideDisk {
    BYTE raw=0xff;RideVolume vol{};bool readOnly=false;
    static RideDisk& self(){static RideDisk d;return d;}
    static DSTATUS status(BYTE){return self().raw==0xff?STA_NOINIT:0;}
    static DRESULT read(BYTE,BYTE* p,DWORD at,UINT n){auto& d=self();return p && n<=256 && span(at,n,d.vol.count)?disk_read(d.raw,p,d.vol.start+at,n):RES_PARERR;}
    static DRESULT write(BYTE,const BYTE* p,DWORD at,UINT n){auto& d=self();return !d.readOnly && p && at && n<=256 && span(at,n,d.vol.count)?disk_write(d.raw,p,d.vol.start+at,n):RES_WRPRT;}
    static DRESULT ioctl(BYTE,BYTE op,void* p){auto& d=self();switch(op){case CTRL_SYNC:return disk_ioctl(d.raw,CTRL_SYNC,nullptr);
        case GET_SECTOR_COUNT:if(p){*(DWORD*)p=d.vol.count;return RES_OK;}break;case GET_SECTOR_SIZE:if(p){*(WORD*)p=512;return RES_OK;}break;
        case GET_BLOCK_SIZE:if(p){*(DWORD*)p=1;return RES_OK;}break;}return RES_PARERR;}
};
// Mount only on the main task. The read-only atlas, LoRa and ride writer take separate turns on SPI.
class RideCard {
    using Row=FlightRow;static constexpr unsigned CS=12,Lora=46,Segment=1024*1024;
    static constexpr unsigned WriteHz=4000000;
    unsigned playbackHz=20000000; // match the read-only atlas
    uint32_t volId=0,volStart=0,volCount=0,session=0,seq=0,fileBytes=0;
    Row first{},tail{};
    bool issue(const char* why,FRESULT fr=FR_OK){reason=why;result=int(fr);return false;}
    bool enough(BYTE proxy,const FATFS& fs,unsigned upcoming){
        uint64_t cb=uint64_t(fs.csize)*512;uint32_t count=fs.n_fatent-2;
        uint64_t keep=(16ull<<20)+upcoming+4*cb;uint32_t free=fs.free_clst;exact=free<=count;
        if(!exact){ // Some cameras leave FSInfo unknown. Prove a lower bound with bounded FAT reads.
            alignas(4) uint8_t bytes[512];free=0;unsigned fatPages=(fs.n_fatent+127)/128;
            unsigned start=fs.last_clst>=2 && fs.last_clst<fs.n_fatent?fs.last_clst/128:0;
            for(unsigned k=0;k<std::min(64u,fatPages) && cb*free<keep;++k){unsigned page=(start+k)%fatPages;
                if(disk_read(proxy,bytes,fs.fatbase+page,1)!=RES_OK)return issue("free-read");
                for(unsigned j=0;j<128;j++){unsigned cl=page*128+j;if(cl>=2 && cl<fs.n_fatent && !(u32(bytes+j*4)&0xfffffff))++free;}}}
        freeMiB=(cb*free)>>20;return cb*free>=keep || issue("space-reserve");
    }
    bool batch(const char* drive,uint32_t boot,const Row* rows,unsigned n){
        char path[80];FRESULT rc;
        if(!session){snprintf(path,sizeof(path),"%s/FIELDLOG",drive);FILINFO st{};rc=f_stat(path,&st);
            if(rc==FR_NO_FILE){if((rc=f_mkdir(path))!=FR_OK)return issue("log-dir",rc);}
            else if(rc!=FR_OK || !(st.fattrib&AM_DIR))return issue("log-dir",rc);
            if(recover){auto run=recover;recover=nullptr;run(drive);}
            for(unsigned i=0;i<8;i++){uint32_t id=i || !boot?esp_random():boot;if(!id)continue;
                snprintf(path,sizeof(path),"%s/FIELDLOG/%08lX",drive,(unsigned long)id);rc=f_mkdir(path);
                if(rc==FR_OK){session=id;seq=1;fileBytes=0;break;}if(rc!=FR_EXIST)return issue("new-session",rc);}
            if(!session)return issue("name-collision");}
        unsigned len=n*sizeof(Row);if(fileBytes+len>Segment){++seq;fileBytes=0;}
        snprintf(path,sizeof(path),"%s/FIELDLOG/%08lX/%08lX.RID",drive,(unsigned long)session,(unsigned long)seq);
        FIL f{};rc=f_open(&f,path,FA_READ|FA_WRITE|(fileBytes?FA_OPEN_EXISTING:FA_CREATE_NEW));if(rc!=FR_OK)return issue("open",rc);
        auto seek=[&](unsigned at){rc=f_lseek(&f,at);return rc==FR_OK && f_tell(&f)==at;};
        auto same=[&](const void* src,unsigned size){alignas(4) uint8_t buf[512];auto p=(const uint8_t*)src;
            while(size){UINT got=0,k=std::min(size,unsigned(sizeof(buf)));rc=f_read(&f,buf,k,&got);
                if(rc!=FR_OK || got!=k || memcmp(buf,p,k))return false;p+=k;size-=k;}return true;};
        bool ok=f_size(&f)==fileBytes;
        if(ok && fileBytes)ok=same(&first,sizeof(Row)) && seek(fileBytes-sizeof(Row)) && same(&tail,sizeof(Row));
        if(!ok || !seek(fileBytes)){f_close(&f);return issue("file-identity",rc);}
        UINT wrote=0;rc=f_write(&f,rows,len,&wrote);FRESULT close=f_close(&f); // f_close performs f_sync and disk CTRL_SYNC.
        if(rc!=FR_OK || wrote!=len || close!=FR_OK)return issue("write-sync",rc!=FR_OK?rc:close);
        rc=f_open(&f,path,FA_READ);if(rc!=FR_OK)return issue("verify-open",rc);
        ok=f_size(&f)==fileBytes+len && seek(fileBytes) && same(rows,len);close=f_close(&f);
        if(!ok || close!=FR_OK)return issue("readback",rc!=FR_OK?rc:close);
        if(!fileBytes)first=rows[0];fileBytes+=len;tail=rows[n-1];reason="verified";result=0;return true;
    }
public:
    // Optional read-only migration on the first already-mounted log volume.
    void (*recover)(const char*)=nullptr;
    // Optional cache transfer after a verified log write on the application task.
    void (*onFlush)(const char*)=nullptr;
    const char* reason="waiting";int result=0;unsigned freeMiB=0,lastMs=0,starts=0,activeMs=0;bool exact=false;
    uint32_t folder()const{return session;}uint32_t file()const{return seq;}uint32_t size()const{return fileBytes;}
    void (*verified)(uint32_t,uint32_t,uint32_t,const Row*,unsigned)=nullptr;
    // Use the same partition guard and free space reserve for the journey archive.
    // A failed history read must leave the recorder's append position intact.
    template<class Use> bool volume(unsigned upcoming,Use use){return access(upcoming,use,false);}
    // Only the playback tape can retry a read from its uncommitted cursor.
    template<class Use> bool playback(Use use){
        if(access(0,use,true))return true;
        if(playbackHz==WriteHz)return false;
        playbackHz=WriteHz;
        return access(0,use,true);
    }
private:
    template<class Use> bool access(unsigned upcoming,Use use,bool reading){
        uint32_t start=millis();
        digitalWrite(Lora,HIGH);pinMode(Lora,OUTPUT);digitalWrite(CS,HIGH);pinMode(CS,OUTPUT);SPI.begin(14,21,13);
        BYTE raw=sdcard_init(CS,&SPI,reading?playbackHz:WriteHz),proxy=0xff;char drive[]="0:";bool mounted=false;auto& d=RideDisk::self();FATFS fs{};
        auto work=[&](){if(raw==0xff || disk_initialize(raw)&(STA_NOINIT|STA_NODISK|STA_PROTECT))return issue("card-unavailable");
            uint32_t sectors=sdcard_num_sectors(raw);RideVolume v;
            if(!rideVolume(sectors,[&](uint32_t at,uint8_t* b){return at<sectors && disk_read(raw,b,at,1)==RES_OK;},v))return issue("volume");
            if(v.id!=volId || v.start!=volStart || v.count!=volCount){session=0;volId=v.id;volStart=v.start;volCount=v.count;}
            if(ff_diskio_get_drive(&proxy)!=ESP_OK || proxy==raw || proxy>=FF_VOLUMES)return issue("no-drive");
#if FF_MULTI_PARTITION
            if(VolToPart[proxy].pd!=proxy || VolToPart[proxy].pt)return issue("drive-map");
#endif
            static const ff_diskio_impl_t ops={RideDisk::status,RideDisk::status,RideDisk::read,RideDisk::write,RideDisk::ioctl};
            d={raw,v,reading};ff_diskio_register(proxy,&ops);drive[0]=char('0'+proxy);mounted=true;auto rc=f_mount(&fs,drive,1);
            if(rc!=FR_OK)return issue("mount",rc);
            if(fs.fs_type!=FS_FAT32 || fs.volbase!=0 || fs.n_fatent<65527 || !fs.csize)return issue("filesystem");
            if(upcoming && !enough(proxy,fs,upcoming))return false;
            return use(drive);};
        bool ok=work();if(mounted){f_mount(nullptr,drive,0);ff_diskio_unregister(proxy);}d.raw=0xff;
        if(raw!=0xff)sdcard_uninit(raw);digitalWrite(CS,HIGH);digitalWrite(Lora,HIGH);SPI.end();lastMs=millis()-start;
        ++starts;activeMs+=lastMs;return ok;
    }
public:
    bool commit(uint32_t boot,const Row* rows,unsigned n){
        if(!rows || !n || n>Row::BatchRows)return issue("batch");
        bool ok=volume(n*sizeof(Row),[&](const char* drive){
            if(!batch(drive,boot,rows,n))return false;
            if(verified)verified(session,seq,fileBytes-n*sizeof(Row),rows,n);
            if(onFlush)onFlush(drive);
            return true;
        });
        if(!ok)session=seq=fileBytes=0;
        return ok;
    }
};
}
