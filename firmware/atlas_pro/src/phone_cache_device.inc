// SPDX-License-Identifier: GPL-3.0-only
// Main task only. Share the log writer's mount for the one-time upgrade.
static bool saved=false,loaded=false;
static void saveForecast(){
    if(!aid || !aid->forecastDirty || replay.active())return;
    aid->forecastDirty=false;
    const auto& page=aid->stream.nav.forecast;
    // Leave room for the live LNAV cache, preferences and the bonded device.
    nvs_stats_t stats{};Preferences prefs;bool ok=false;
    if(nvs_get_stats(nullptr,&stats)==ESP_OK && stats.free_entries>300 && prefs.begin("atlas_prefs",false)){
        ok=prefs.putBytes("gpsPred1",&page,sizeof page)==sizeof page;
        prefs.end();
    }
    Serial.printf("PHONE forecast save=%d free_entries=%u\n",ok,unsigned(stats.free_entries));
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
    auto mem=ps_malloc(sizeof(OrbitCache));if(!mem)return;
    auto cache=new(mem) OrbitCache;
    if(aid->dirty){free(cache);loaded=true;return;}
    Preferences prefs;bool ok=false;
    if(prefs.begin("atlas_prefs",true)){
        auto& pred=aid->stream.nav.forecast;
        if(!pred.mask && prefs.getBytesLength("gpsPred1")==sizeof pred &&
           (prefs.getBytes("gpsPred1",&pred,sizeof pred)!=sizeof pred || !pred.intact() ||
            !pred.covers(time(nullptr))))pred={};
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
