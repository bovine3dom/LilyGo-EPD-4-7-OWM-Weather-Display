// SPDX-License-Identifier: GPL-3.0-only
// USB-only. Keep the read-only atlas mount and the guarded writer separate.
namespace wideTest {
struct TrialFiles {
    char dir[9]{};
    bool created[eur::RideRefs::Tables]{};
    eur::RideVolume volume{};
    bool same()const{
        auto& v=eur::RideDisk::self().vol;
        return v.id==volume.id && v.start==volume.start && v.count==volume.count;
    }
    bool save(unsigned k,const eur::ObjectRef& ref,const eur::MotionSample& sample){
        return rideCard.volume(sample.size,[&](const char* drive){
            char path[96];
            if(!*dir){
                snprintf(dir,sizeof(dir),"Q%07X",unsigned(esp_random()&0xfffffff));
                snprintf(path,sizeof(path),"%s/%s",drive,dir);
                if(f_mkdir(path)!=FR_OK){*dir=0;return false;}
                volume=eur::RideDisk::self().vol;
            }
            if(!same() || created[k])return false;
            snprintf(path,sizeof(path),"%s/%s/%.64s.lz4",drive,dir,ref.hash);
            FIL f{};
            if(f_open(&f,path,FA_CREATE_NEW|FA_WRITE)!=FR_OK)return false;
            created[k]=true;
            unsigned i=0;
            while(i<sample.size && !ui.occupied()){
                UINT n=std::min(16384u,sample.size-i),written=0;
                if(f_write(&f,sample.bytes.get()+i,n,&written)!=FR_OK || n!=written)break;
                i+=n;serviceReceiver();delay(1);
            }
            return f_close(&f)==FR_OK && i==sample.size;
        });
    }
    bool remove(const eur::RideRefs& refs){
        if(!*dir)return true;
        return rideCard.volume(0,[&](const char* drive){
            if(!same())return false;
            char path[96];bool ok=true;
            for(unsigned k=0;k<eur::RideRefs::Tables;++k)if(created[k]){
                snprintf(path,sizeof(path),"%s/%s/%.64s.lz4",drive,dir,refs.motion[k].hash);
                if(f_unlink(path)!=FR_OK)ok=false;
            }
            snprintf(path,sizeof(path),"%s/%s",drive,dir);
            return ok && f_unlink(path)==FR_OK;
        });
    }
};
// A cold and a warm pass each have one overall read budget, plus one
// header per source. Deduplicate after the timed control runs.
struct PageList {
    uint32_t rows[2*(eur::AtlasCache::PayloadBlocks+eur::RideRefs::Tables)];
    unsigned n=0;
    void add(unsigned source,uint32_t page){
        if(n<std::size(rows))rows[n]=(source<<24)|page;
        ++n;
    }
    bool pack(TrialFiles& temp){
        if(!n || n>std::size(rows))return false;
        std::sort(rows,rows+n);n=std::unique(rows,rows+n)-rows;
        unsigned at=0,stored=0;
        while(at<n){
            auto k=rows[at]>>24,first=at;
            while(at<n && rows[at]>>24==k)rows[at++]&=0xffffff;
            if(at-first==1 && !rows[first])continue;
            sdTerrain.invalidate();sdTerrain.beginBoard();
            auto files=sdTerrain.rideFiles();auto& ref=files.refs->motion[k];
            badge::MapBytes in;eur::MotionSample sample;
            bool ok=files.open(files.ctx,3,ref,in) && sample.build(ref,rows+first,at-first,[&](unsigned page,uint8_t* out){
                serviceReceiver();
                if(ui.occupied() || digitalRead(0)==LOW)return false;
                return in.get(page*4096,out,4096);
            });
            sdTerrain.finish(relief);
            if(!ok || !sdTerrain.timetableId() || !temp.save(k,ref,sample))return false;
            Serial.printf("WIDEBENCH pack source=%u requested=%u stored=%u shuffled=%u bytes=%u\n",
                          k,at-first,sample.stored,sample.shuffled,sample.size);
            stored+=sample.stored;delay(1);
        }
        return stored>0;
    }
};
void comparePacks(){
    if(!sdTerrain.closed() || !rideCard.exact || rideCard.freeMiB<32 || battery.soc<20 || battery.soc>100){
        Serial.println("WIDEBENCH pack unavailable");return;
    }
    static PageList* capture=nullptr;
    badge::MapBuf<PageList> pages((PageList*)ps_malloc(sizeof(PageList)));
    if(!pages)return;
    capture=new(pages.get()) PageList;
    sdTerrain.probeDir="";sdTerrain.motionHits=0;
    sdTerrain.recordPage=[](unsigned k,uint32_t page){capture->add(k,page);};
    run(6,false);
    sdTerrain.recordPage=nullptr;capture=nullptr;
    TrialFiles temp;
    bool ok=sdTerrain.timetableId() && !ui.occupied() && pages->pack(temp);
    if(ok){
        sdTerrain.probeDir=temp.dir;sdTerrain.motionHits=0;
        run(6,false);
        ok=sdTerrain.motionHits>0;
    }
    sdTerrain.probeDir=nullptr;sdTerrain.invalidate();relief.grid.cached=nullptr;
    bool clean=temp.remove(*sdTerrain.rideFiles().refs);
    Serial.printf("WIDEBENCH pack ok=%u hits=%u cleanup=%u dir=%s\n",unsigned(ok),sdTerrain.motionHits,unsigned(clean),temp.dir);
}
}
