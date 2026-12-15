// SPDX-License-Identifier: GPL-3.0-only
// Main task only. Share the log writer's mount for the one-time upgrade.
static bool saved=false,loaded=false;
// Two alternating files on an already mounted ride volume. Only forecast
// records go here. Keep settings space for the bond and live LNAV fragments.
static void forecastFlush(const char* drive){
    static bool checked=false;
    if(!aid || !gpsClock.known || replay.active() || (checked && !aid->forecastDirty))return;
    constexpr uint32_t Tag=0x31504547; // GEP1
    struct Snapshot {
        uint32_t tag=0,crc=0;
        ridebook::pixel::ForecastPage page;
        uint32_t checksum()const{
            return ridebook::record_crc(reinterpret_cast<const uint8_t*>(&page),sizeof page);
        }
    } snapshot;
    auto& current=aid->stream.nav.forecast;
    const auto now=time(nullptr);
    char path[2][48];
    uint32_t refs[2]{};
    bool writable[2]{};
    for(unsigned i=0;i<2;++i){
        snprintf(path[i],sizeof path[i],"%s/FIELDLOG/GPS%u.EPH",drive,i);
        FIL f{};auto rc=f_open(&f,path[i],FA_READ);
        if(rc==FR_NO_FILE){writable[i]=true;continue;}
        if(rc!=FR_OK)continue;
        UINT got=0;
        bool read=f_size(&f)<=sizeof snapshot && f_read(&f,&snapshot,sizeof snapshot,&got)==FR_OK;
        f_close(&f);
        if(!read || (got && (got<4 || snapshot.tag!=Tag)))continue;
        writable[i]=true;
        if(got!=sizeof snapshot || snapshot.crc!=snapshot.checksum() || !snapshot.page.intact())continue;
        const auto& page=snapshot.page;
        refs[i]=page.reference;
        if(!page.covers(now))continue;
        if(!current.covers(now) || page.newerThan(current)){
            current=page;aid->cursor=0;
            Serial.printf("PHONE forecast SD restore=%d reference=%u\n",__builtin_popcount(page.mask),page.reference);
        }
        if(current.reference==page.reference && current.start==page.start)aid->forecastDirty=false;
    }
    checked=true;
    if(!aid->forecastDirty || !current.covers(now))return;
    unsigned slot=refs[0]>refs[1]?1:0;
    if(!writable[slot])slot^=1;
    if(!writable[slot])return;
    snapshot.tag=Tag;snapshot.page=current;snapshot.crc=snapshot.checksum();
    FIL f{};UINT wrote=0;
    if(f_open(&f,path[slot],FA_CREATE_ALWAYS|FA_WRITE)!=FR_OK)return;
    bool ok=f_write(&f,&snapshot,sizeof snapshot,&wrote)==FR_OK && wrote==sizeof snapshot;
    ok=f_close(&f)==FR_OK && ok;
    aid->forecastDirty=!ok;
    Serial.printf("PHONE forecast SD save=%d slot=%u reference=%u\n",ok,slot,current.reference);
}
static bool allocate(){
    if(!aid){auto mem=ps_malloc(sizeof(Assistance));if(mem)aid.reset(new(mem) Assistance);}
    return bool(aid);
}
static void saveCache(){
    if(!aid || !aid->dirty || !gpsClock.known || replay.active())return;
    auto mem=ps_malloc(sizeof(OrbitCache));if(!mem)return;
    auto cache=new(mem) OrbitCache;
    cache->save(aid->stream,millis(),badge::clockUs()/1000);
    Preferences prefs;bool ok=false;
    if(prefs.begin("atlas_prefs",false)){
        ok=prefs.putBytes("lnav1",cache,cache->size())==cache->size();prefs.end();
    }
    Serial.printf("PHONE cache save=%d blocks=%u bytes=%u\n",ok,cache->n,unsigned(cache->size()));
    free(cache);aid->dirty=!ok;saved=ok;
}
static void recoverCache(const char* drive){
    if(!gpsClock.known || saved || replay.active() || !allocate() || aid->parts)return;
    using Row=badge::FlightRow;
    // The writer appends a random eight-hex directory on each boot. Inspect
    // only the last segment of the last three directories in insertion order.
    auto scan=[](const char* path,bool folder,auto visit){
        FF_DIR dir{};FILINFO entry{};
        if(f_opendir(&dir,path)!=FR_OK)return;
        while(f_readdir(&dir,&entry)==FR_OK && *entry.fname){
            if(bool(entry.fattrib&AM_DIR)!=folder || strlen(entry.fname)<8)continue;
            if(strcmp(entry.fname+8,folder?"":".RID"))continue;
            char* end=nullptr;auto id=strtoul(entry.fname,&end,16);
            if(end==entry.fname+8 && id)visit(uint32_t(id));
        }
        f_closedir(&dir);
    };
    char path[80];uint32_t dirs[3]{};unsigned n=0;
    snprintf(path,sizeof(path),"%s/FIELDLOG",drive);
    scan(path,true,[&](uint32_t id){dirs[n++%3]=id;});
    constexpr unsigned Rows=2048;
    auto rows=static_cast<Row*>(ps_malloc(Rows*sizeof(Row)));if(!rows)return;
    unsigned parts=0;
    for(unsigned i=std::min(n,3u);i;--i){
        auto dir=dirs[(n-i)%3];uint32_t file=0;
        snprintf(path,sizeof(path),"%s/FIELDLOG/%08lX",drive,(unsigned long)dir);
        scan(path,false,[&](uint32_t id){file=std::max(file,id);});
        if(!file)continue;
        snprintf(path,sizeof(path),"%s/FIELDLOG/%08lX/%08lX.RID",drive,(unsigned long)dir,(unsigned long)file);
        FIL f{};if(f_open(&f,path,FA_READ)!=FR_OK)continue;
        unsigned bytes=f_size(&f)/sizeof(Row)*sizeof(Row),take=std::min(bytes,unsigned(Rows*sizeof(Row)));
        UINT got=0;
        bool ok=take && f_lseek(&f,bytes-take)==FR_OK && f_read(&f,rows,take,&got)==FR_OK && got==take;
        f_close(&f);
        if(ok)parts+=OrbitCache::recover(aid->stream,rows,take/sizeof(Row),millis(),badge::clockUs()/1000);
    }
    free(rows);Serial.printf("PHONE cache journal=%u\n",parts);
    aid->dirty=true; // An empty snapshot also completes the migration.
    saveCache();reportOrbits();
}
static void loadCache(){
    if(loaded || !sdOnly || !panel.linked || !gpsClock.known || replay.active() || !allocate())return;
    rideCard.onFlush=forecastFlush;
    auto mem=ps_malloc(sizeof(OrbitCache));if(!mem)return;
    auto cache=new(mem) OrbitCache;
    if(aid->dirty){free(cache);loaded=true;return;}
    Preferences prefs;bool ok=false;
    if(prefs.begin("atlas_prefs",true)){
        auto bytes=prefs.getBytesLength("lnav1");
        if(bytes && bytes<=sizeof(OrbitCache) && prefs.getBytes("lnav1",cache,bytes)==bytes)
            ok=cache->restore(aid->stream,bytes,millis(),badge::clockUs()/1000);
        prefs.end();
    }
    free(cache);loaded=true;
    if(!ok)rideCard.recover=recoverCache;
    Serial.printf("PHONE cache restore=%d ready=%u\n",ok,aid->stream.nav.ready(badge::clockUs()/1000));
    reportOrbits();
}
