// SPDX-License-Identifier: GPL-3.0-only
// Included on the application task. The recorder owns the original data.
namespace saved {
using namespace badge::history;
Index index;
void verified(uint32_t folder,uint32_t file,uint32_t offset,const badge::FlightRow* rows,unsigned n){
    index.batch(folder,file,offset,rows,n);
}
bool save(const ridebook::RideMeter& end,ridebook::Identity id){
    auto mem=ps_malloc(sizeof(Header));if(!mem || !cardRide){free(mem);return false;}
    badge::MapBuf<Header> h(new(mem) Header);
    if(!id.start_utc)id.start_utc=index.startUtc;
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
        if(rideCard.volume(0,[&](const char* drive){return a->scan(drive,folder,split,crc,[]{delay(1);});}))
            ok=rideCard.volume(Files::space(a->index),[&](const char* drive){return a->save(drive,crc);});
    }
    Serial.printf("IMPORT verified=%u seq=%u frames=%u slot=%u result=%s\n",ok,unsigned(a->h.sequence),a->index.size(),slot,rideCard.reason);
    a->~Import();free(a);
}
struct Browser {
    Header h;
    ridebook::SavedRide ride;
    Playback player;
    unsigned shown=UINT32_MAX;
    bool card=false;
    bool playable()const{return card && ride.ok && h.visible;}
    // S3 and the footer advance through the stops, then through the rides.
    // Keep the eight old flash records accessible after the card journeys.
    void read(unsigned page){
        if(shown==page)return;
        shown=page;
        if(page && ride.ok && ride.sheet+1<ridebook::sheetsFor(ride.visits())){++ride.sheet;return;}
        unsigned rank=page && ride.ok && ride.rank<ride.count?ride.rank:0;
        badge::Store old(false);ridebook::readHistory(old,0,ride,true);
        unsigned legacy=ride.count,entries=0;
        bool mounted=rideCard.volume(0,[&](const char* drive){return Files::get(drive,rank,h,entries);});
        card=mounted && rank<entries;
        if(card){
            memcpy(ride.bytes,h.summary,sizeof(ride.bytes));ride.sheet=0;ride.ok=true;
        }else if(!mounted){
            if(!legacy || entries){ride.ok=false;return;}
            entries=0;rank%=legacy;
        }else if(rank>=entries+legacy){ride.ok=!entries && !legacy;ride.count=0;return;}
        if(!card)ridebook::readHistory(old,rank-entries,ride,true);
        ride.count=entries+legacy;ride.rank=rank+1;
        Serial.printf("JOURNEY rank=%u total=%u card=%u frames=%u\n",ride.rank,ride.count,card,card?unsigned(h.frames):0);
    }
    void paint(badge::CardInk& ink){
        bool ok=!player.needsRead() || rideCard.volume(0,[&](const char* drive){
            return Files::frame(drive,h,player.cursor,player.sample);
        });
        player.complete(ok,millis());
        player.paint(ink,ok,[](badge::CardInk& c,const badge::Page& p,const badge::ServiceLabels& safe){
            sdTerrain.beginFrame();sdTerrain.draw(relief,c,p,false,safe);sdTerrain.finish(relief);
        });
    }
};
badge::MapBuf<Browser> browser;
bool playable(){return browser && browser->playable();}
void history(badge::CardInk& ink,unsigned page){
    if(!browser){auto p=ps_malloc(sizeof(Browser));if(p)browser.reset(new(p) Browser);}
    if(!browser){badge::header(ink,"History unavailable");return;}
    browser->read(page);
    badge::drawSaved(ink,browser->ride,timetable,browser->card?browser->h.names:nullptr,playable());
}
}
