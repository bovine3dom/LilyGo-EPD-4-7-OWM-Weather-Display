// SPDX-License-Identifier: GPL-3.0-only
// Included on the application task. The recorder owns the original data.
namespace saved {
using namespace badge::history;
Index index;
badge::MapBuf<Tape> tape;
#ifdef H752_GNSS_LAB
struct Skyline {badge::FlashSkyline scan;eur::CardSkyline terrain;};
badge::MapBuf<Skyline> skyline;
#endif
void close(){
    tape.reset();
#ifdef H752_GNSS_LAB
    skyline.reset();
#endif
}
void status(){
    if(!tape)return;
    auto& t=*tape;auto& c=t.clock;
    Serial.printf("INPUT tick=%u utc=%u rate=%u fixes=%u sky=%u actions=%u unresolved=%u pause=%d skip=%d end=%d error=%d directions=%u votes=%u\n",
        unsigned(c.tick),unsigned(c.utc()),c.speeds[c.rate],t.fixes,t.reports,t.actions,t.unresolved,c.paused,c.skip,c.finished,c.error,t.skies,t.votes);
}
void controls(badge::CardInk& ink){
    auto& t=*tape;badge::history::controls(ink,t.clock,t.fixes,t.reports,t.actions,t.unresolved);
}
const char* flag(){
    auto& c=tape->clock;
    if(c.error)return "Read error";
    if(c.finished)return "Replay end";
    if(c.paused)return "Paused";
    if(c.skip)return "Seeking";
    static char text[16];snprintf(text,sizeof(text),"Replay %ux",c.speeds[c.rate]);return text;
}
void verified(uint32_t folder,uint32_t file,uint32_t offset,const badge::FlightRow* rows,unsigned n){
    index.batch(folder,file,offset,rows,n);
}
// Use a separate lookup and close the SPI reader before mounting the log
// volume. The active journey's candidate list and route stay untouched.
Window resolve(const Edges& log,Window measured={}){
    if(!log.last.known())return measured;
    auto mem=ps_malloc(sizeof(eur::RideLookup));if(!mem)return measured;
    badge::MapBuf<eur::RideLookup> search(new(mem) eur::RideLookup);
    sdTerrain.beginFrame();
    if(sdTerrain.open(relief) && sdTerrain.timetableId() && search->begin(sdTerrain.rideFiles())){
        auto id=ridebook::record_crc((const uint8_t*)sdTerrain.timetableId(),64);
        measured=Bookends::resolve(log,*search,id,measured);
    }
    sdTerrain.finish(relief);return measured;
}
bool save(const ridebook::RideMeter& end,ridebook::Identity id){
    auto mem=ps_malloc(sizeof(Header));if(!mem || !cardRide){free(mem);return false;}
    badge::MapBuf<Header> h(new(mem) Header);
    const uint32_t at=trip.lastAt+uint32_t(end.elapsed_ms-trip.meter.elapsed_ms);
    index.sources.betweenSeconds=cardRide->connection.elapsed(at)/1000;
    if(!id.start_utc)id.start_utc=index.startUtc;
    index.window=resolve(index.edges,cardRide->stops.measured);
    bool ok=rideCard.volume(Files::space(index),[&](const char* drive){
        return Files::save(drive,index,end,id,cardRide->stops,esp_random(),*h);
    });
    Serial.printf("JOURNEY saved=%u seq=%u frames=%u missed=%u\n",ok,unsigned(h->sequence),index.size(),unsigned(index.missed));
    return ok;
}
void import(unsigned slot,unsigned split,uint32_t folder,uint32_t crc){
    auto mem=ps_malloc(sizeof(Import));
    if(!mem){Serial.println("IMPORT allocation");return;}
    auto* a=new(mem) Import;
    badge::Store old(false);
    int n=old.read(slot,a->raw,sizeof(a->raw));
    bool ok=false;
    if(n>0){
        a->length=n;
        if(rideCard.volume(0,[&](const char* drive){return a->scan(drive,folder,split,crc,[]{delay(1);});})){
            a->index.window=resolve(a->index.edges);
            ok=rideCard.volume(Files::space(a->index),[&](const char* drive){return a->save(drive,crc);});
        }
    }
    Serial.printf("IMPORT verified=%u seq=%u frames=%u slot=%u result=%s\n",ok,unsigned(a->h.sequence),a->index.size(),slot,rideCard.reason);
    a->~Import();free(a);
}
struct Browser {
    Header h;
    Window window;
    ridebook::SavedRide ride;
    unsigned shown=UINT32_MAX;
    bool card=false;
    bool playable()const{return card && ride.ok && h.sources.valid();}
    // S3 and the footer advance through the stops, then through the rides.
    // Keep the eight old flash records accessible after the card journeys.
    void read(unsigned page){
        if(shown==page)return;
        shown=page;
        if(page && ride.ok && ride.sheet+1<ridebook::sheetsFor(ride.visits())){++ride.sheet;return;}
        unsigned rank=page && ride.ok && ride.rank<ride.count?ride.rank:0;
        badge::Store old(false);ridebook::readHistory(old,0,ride,true);
        unsigned legacy=ride.count,entries=0;
        window={};Edges log;bool rebuild=false;
        bool mounted=rideCard.volume(0,[&](const char* drive){
            if(!Files::get(drive,rank,h,entries))return false;
            if(rank<entries){
                window=h.window;
                if(!window.valid() && !h.noService && h.sources.valid() && !Files::cached(drive,h,window)){
                    auto mem=ps_malloc(sizeof(Reader));
                    if(mem){
                        badge::MapBuf<Reader> reader(new(mem) Reader);
                        rebuild=reader->catalog(drive,h.sources,log,[]{delay(1);});
                    }
                }
            }
            return true;
        });
        card=mounted && rank<entries;
        if(card){
            if(rebuild){
                window=resolve(log);
                if(window.valid())rideCard.volume(sizeof(Files::Cache),[&](const char* drive){return Files::cache(drive,h,window);});
            }
            if(window.valid())Serial.printf("JOURNEY clip=%u..%u ticks=%u..%u rebuilt=%u\n",
                unsigned(window.from.utc),unsigned(window.to.utc),unsigned(window.from.tick),unsigned(window.to.tick),unsigned(rebuild));
            memcpy(ride.bytes,h.summary,sizeof(ride.bytes));ride.sheet=0;ride.ok=true;
        }else if(!mounted){
            if(!legacy || entries){ride.ok=false;return;}
            entries=0;rank%=legacy;
        }else if(rank>=entries+legacy){ride.ok=!entries && !legacy;ride.count=0;return;}
        if(!card)ridebook::readHistory(old,rank-entries,ride,true);
        ride.count=entries+legacy;ride.rank=rank+1;
        Serial.printf("JOURNEY rank=%u total=%u card=%u frames=%u\n",ride.rank,ride.count,card,card?unsigned(h.frames):0);
    }
};
badge::MapBuf<Browser> browser;
bool playable(){return browser && browser->playable();}
void history(badge::CardInk& ink,unsigned page){
    if(!browser){auto p=ps_malloc(sizeof(Browser));if(p)browser.reset(new(p) Browser);}
    if(!browser){badge::header(ink,"History unavailable");return;}
    browser->read(page);
    badge::drawSaved(ink,browser->ride,timetable,browser->card?browser->h.names:nullptr,playable(),
                     browser->card?browser->h.sources.betweenSeconds:0,&browser->window,&zones);
}
}
uint32_t rideNow(uint32_t real){return saved::tape?saved::tape->clock.tick:real;}
time_t rideUtc(uint32_t real){
    if(saved::tape)return saved::tape->clock.utc();
    return replay.active()?time_t(replay.utc(real)):time(nullptr);
}
