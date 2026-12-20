// SPDX-License-Identifier: GPL-3.0-only
// Explicit USB maintenance job. The map, GPS, Assist and journal have
// exclusive use of the card again between chunks. Never edit an atlas object.
namespace motionBuild {
using eur::MotionPack;
struct Hash {
    mbedtls_sha256_context ctx{};
    Hash(){mbedtls_sha256_init(&ctx);}
    ~Hash(){mbedtls_sha256_free(&ctx);}
    bool begin(){return !mbedtls_sha256_starts_ret(&ctx,0);}
    bool add(const uint8_t* data,unsigned n){return !n || !mbedtls_sha256_update_ret(&ctx,data,n);}
    bool end(uint8_t* out){return !mbedtls_sha256_finish_ret(&ctx,out);}
};
struct Job {
    static constexpr unsigned Pages=64,Chunk=Pages*MotionPack::Page;
    MotionPack pack;
    eur::ObjectRef ref{};
    eur::RideVolume volume{};
    Hash source,payload;
    uint8_t expected[32]{};
    char temp[48]{},name[96]{};
    unsigned mask=0,k=0,offset=0,verified=0,createdAt=0,reportAt=0;
    bool created=false;
    bool same()const{
        auto& v=eur::RideDisk::self().vol;
        return v.id==volume.id && v.start==volume.start && v.count==volume.count;
    }
    void report(const char* state)const{
        Serial.printf("MOTION %s pending=%02X source=%u read=%u total=%u packed=%u verified=%u elapsed_ms=%u temp=%s\n",
                      state,mask,k,offset,ref.bytes,pack.size,verified,unsigned(millis()-createdAt),created?temp:"-");
    }
    static bool seek(FIL& f,unsigned pos){return f_lseek(&f,pos)==FR_OK && f_tell(&f)==pos;}
    static bool transfer(FIL& f,uint8_t* bytes,unsigned len,bool write){
        while(len){
            UINT n=std::min(len,16384u),done=0;
            auto result=write?f_write(&f,bytes,n,&done):f_read(&f,bytes,n,&done);
            if(result!=FR_OK || n!=done)return false;
            bytes+=n;len-=n;serviceReceiver();
        }
        return true;
    }
    bool read(bool check,unsigned at,uint8_t* p,unsigned n){
        return sdTerrain.packRead([&](const char* drive){
            char path[110];FIL f{};
            if(check)snprintf(path,sizeof(path),"%s%s",drive,temp);
            else snprintf(path,sizeof(path),"%sFIELDATLAS/objects/%.2s/%s.bin",drive,ref.hash,ref.hash);
            if(f_open(&f,path,FA_READ)!=FR_OK)return false;
            bool ok=f_size(&f)==(check?pack.size:ref.bytes) && seek(f,at) && transfer(f,p,n,false);
            return f_close(&f)==FR_OK && ok;
        });
    }
    bool select(){
        auto& entries=sdTerrain.rideFiles().refs->motion;
        unsigned smallest=UINT32_MAX;
        for(unsigned i=0;i<eur::RideRefs::Tables;++i)if((mask>>i&1) && entries[i].bytes<smallest){
            k=i;smallest=entries[i].bytes;
        }
        ref=entries[k];offset=verified=0;
        createdAt=reportAt=millis();
        if(!pack.begin(ref) || !source.begin() || !payload.begin())return false;
        snprintf(name,sizeof(name),"FIELDATLAS/fast/%s.lz4",ref.hash);
        snprintf(temp,sizeof(temp),"FIELDATLAS/fast/P%07X.TMP",unsigned(esp_random()&0xfffffff));
        // Reserve even the largest possible result, plus the recorder's reserve.
        unsigned room=pack.header+ref.bytes/MotionPack::Page*MotionPack::Block;
        return rideCard.volume(room,[&](const char* drive){
            char path[110];FILINFO info{};
            if(!rideCard.exact)return false;
            snprintf(path,sizeof(path),"%s/%s",drive,name);
            auto rc=f_stat(path,&info);
            if(rc==FR_OK){report("exists");mask&=~(1u<<k);return true;}
            if(rc==FR_NO_PATH){
                snprintf(path,sizeof(path),"%s/FIELDATLAS/fast",drive);
                if(f_mkdir(path)!=FR_OK)return false;
            }else if(rc!=FR_NO_FILE)return false;
            snprintf(path,sizeof(path),"%s/%s",drive,temp);
            FIL f{};if(f_open(&f,path,FA_CREATE_NEW|FA_WRITE)!=FR_OK)return false;
            volume=eur::RideDisk::self().vol;created=true;
            bool ok=transfer(f,pack.index.get(),pack.header,true);
            return f_close(&f)==FR_OK && ok;
        });
    }
    bool build(uint8_t* raw){
        unsigned n=std::min(Chunk,ref.bytes-offset),room=n/MotionPack::Page*MotionPack::Block;
        badge::MapBuf<uint8_t> block((uint8_t*)ps_malloc(room));
        if(!block || !read(false,offset,raw,n) || !source.add(raw,n))return false;
        unsigned before=pack.size;
        if(!pack.append(offset/MotionPack::Page,n/MotionPack::Page,nullptr,block.get(),room,[&](unsigned page,uint8_t* dst){
            if(!(page%8))serviceReceiver();
            memcpy(dst,raw+(page*MotionPack::Page-offset),MotionPack::Page);return true;
        }))return false;
        offset+=n;unsigned len=pack.size-before;
        if(!payload.add(block.get(),len))return false;
        bool last=offset==ref.bytes;
        if(last){
            uint8_t hash[32];
            if(!source.end(hash) || !eur::RideLookup::matches(hash,ref) || !pack.finish() ||
               !payload.end(expected) || !source.begin())return false;
        }
        return rideCard.volume(len+512,[&](const char* drive){
            if(!same())return false;
            char path[64];snprintf(path,sizeof(path),"%s/%s",drive,temp);
            FIL f{};if(f_open(&f,path,FA_WRITE|FA_OPEN_EXISTING)!=FR_OK)return false;
            bool ok=f_size(&f)==before && seek(f,before) && transfer(f,block.get(),len,true);
            if(ok && last)ok=seek(f,0) && transfer(f,pack.index.get(),pack.header,true);
            return f_close(&f)==FR_OK && ok;
        });
    }
    bool verify(uint8_t* raw){
        unsigned n=std::min(Chunk,pack.size-verified);
        if(!read(true,verified,raw,n))return false;
        unsigned skip=verified?0:pack.header;
        if(skip>n || (skip && memcmp(raw,pack.index.get(),skip)) || !source.add(raw+skip,n-skip))return false;
        verified+=n;
        if(verified<pack.size)return true;
        uint8_t hash[32];if(!source.end(hash) || memcmp(hash,expected,32))return false;
        if(!rideCard.volume(0,[&](const char* drive){
            if(!same())return false;
            char path[64],finalPath[110];FILINFO info{};
            snprintf(path,sizeof(path),"%s/%s",drive,temp);
            snprintf(finalPath,sizeof(finalPath),"%s/%s",drive,name);
            return f_stat(path,&info)==FR_OK && info.fsize==pack.size && f_stat(finalPath,&info)==FR_NO_FILE &&
                   f_rename(path,finalPath)==FR_OK;
        }))return false;
        created=false;mask&=~(1u<<k);sdTerrain.newPack();report("installed");return true;
    }
    bool step(){
        if(!created){
            bool ok=select();if(ok && created)report("begin");return ok;
        }
        auto& current=sdTerrain.rideFiles().refs->motion[k];
        if(ref.bytes!=current.bytes || strcmp(ref.hash,current.hash))return false;
        badge::MapBuf<uint8_t> raw((uint8_t*)ps_malloc(Chunk));
        if(!raw)return false;
        bool ok=offset<ref.bytes?build(raw.get()):verify(raw.get());
        if(ok && created && millis()-reportAt>=30000){report("progress");reportAt=millis();}
        return ok;
    }
    void stop(const char* why){
        report(why);mask=0;pack=MotionPack{};
        // Leave an interrupted temp file for inspection. Only a verified
        // rename can make a new accelerator visible to the reader.
        created=false;
    }
} job;
bool powered(){return h752::supply(battery)==h752::Supply::Usb && battery.soc>=20 && battery.soc<=100;}
void command(unsigned c){
    if(c=='?'){job.report(job.mask?"running":"idle");return;}
    if(c=='x'){if(job.mask)job.stop("cancelled");return;}
    if(job.mask || !ready || !sdOnly || !sdTerrain.timetableId() || !powered() || !rideCard.exact ||
       ecoActive || testOwns || replay.active() || lowPower || tripped || !rail || !sdTerrain.closed()){
        Serial.println("MOTION busy");return;
    }
    auto& entries=sdTerrain.rideFiles().refs->motion;
    for(unsigned i=0;i<eur::RideRefs::Tables;++i)if(entries[i].bytes && (c=='a' || c=='0'+i))job.mask|=1u<<i;
    Serial.printf("MOTION requested=%02X\n",job.mask);
}
void tick(bool idle){
    if(!job.mask)return;
    if(!powered() || lowPower || tripped){job.stop("power");return;}
    if(!idle || ecoActive || !sdTerrain.closed() || !sdTerrain.timetableId() || ui.occupied() ||
       touchMap || redraw || !screen.isIdle() || badge::phone::radio::active)return;
    if(!job.step())job.stop("error");
    else if(!job.mask)job.stop("done");
}
}
