// SPDX-License-Identifier: GPL-3.0-only
// USB-only, read-only experiments. The probes use their own station and ride state.
namespace profile {
unsigned mhz=20;
void directory(bool board){
    using namespace badge;
    auto mem=ps_malloc(sizeof(card::BoardDirectory));
    MapBuf<card::BoardDirectory> d;
    if(!mem)return;
    d.reset(new(mem) card::BoardDirectory);
    sdTerrain.invalidate();unsigned before=sdTerrain.starts,bytes=sdTerrain.readBytes;
    auto t=micros();sdTerrain.beginBoard();
    bool ok=(sdTerrain.known || sdTerrain.open(relief)) && sdTerrain.timetableId() && d->begin(sdTerrain.rideFiles());
    sdTerrain.finish(relief);
    auto opened=micros()-t;
    Serial.printf("PERF keys mhz=%u ok=%u sites=%u mounts=%u bytes=%u us=%u free=%u largest=%u\n",
        mhz,ok,d->size(),sdTerrain.starts-before,sdTerrain.readBytes-bytes,unsigned(opened),ESP.getFreePsram(),ESP.getMaxAllocPsram());
    if(ok){
        uint16_t ids[325];unsigned id=0;
        for(auto q:{"","l","lo","london","waterloo","london waterloo"}){
            auto a=micros();auto n=d->search(q,false,ids);
            if(!n)break;
            id=ids[0];Serial.printf("PERF type mhz=%u letters=%u count=%u id=%u us=%u\n",mhz,strlen(q),n,id,unsigned(micros()-a));
        }
        if(board){
            auto m=ps_malloc(sizeof(card::RideLookup));
            if(m){
                auto lookup=new(m) card::RideLookup;
                for(int pass=0;pass<2;++pass){
                    bytes=sdTerrain.readBytes;before=sdTerrain.starts;t=micros();sdTerrain.beginBoard();
                    ok=d->scan(*lookup,sdTerrain.rideFiles(),id,1797418680,ridebook::Relation::Here,0);
                    sdTerrain.finish(relief);auto scan=micros()-t;
                    auto n=d->search("portsmouth",true,ids);
                    if(n)d->filter(ids[0],zones);
                    Serial.printf("PERF board mhz=%u pass=%d ok=%u departures=%u options=%u mounts=%u bytes=%u scan_us=%u total_us=%u\n",
                        mhz,pass,ok,d->departures(),d->n,sdTerrain.starts-before,sdTerrain.readBytes-bytes,unsigned(scan),unsigned(micros()-t));
                    if(!ok)break;
                    for(auto q:{"","p","po","portsmouth"}){
                        auto tt=micros();auto c=d->search(q,true,ids);
                        Serial.printf("PERF onward letters=%u count=%u us=%u\n",strlen(q),c,unsigned(micros()-tt));
                    }
                }
                lookup->~RideLookup();free(m);
            }
        }
    }
    d->close();d->~BoardDirectory();
}
void motion(){
    using namespace badge;
    if(!detached || manualDirty || !mapView(view) || !vectorBase)return;
    MapBuf<uint8_t> buf((uint8_t*)ps_malloc(field::Plane));if(!buf)return;
    ScrollSheet capture;capture.capture(base,displayed,MapRows,true);CardInk ink{buf.get(),{}};
    for(unsigned twist=0;twist<2;++twist){
        unsigned us[15],back[15],pens[15],halo[15];unsigned completed=0;
        for(unsigned i=0;i<15;++i){
            auto p=displayed;p.x+=int((i+1)*p.scale*4);
            if(twist){float a=.03f*(i+1);p.scale*=1-.025f*i;
                p.ux=displayed.ux*cosf(a)-displayed.uy*sinf(a);
                p.uy=displayed.uy*cosf(a)+displayed.ux*sinf(a);}
            auto a=micros();ink.clear();completed+=sdTerrain.preview(capture,ink,p,MapRows);
            us[i]=micros()-a;const auto& layer=sdTerrain.profileTracks();
            back[i]=layer.groundUs;pens[i]=layer.penUs;halo[i]=layer.haloUs;delay(1);
        }
        std::sort(us,us+15);
        if(twist){
            std::sort(back,back+15);std::sort(pens,pens+15);std::sort(halo,halo+15);
            Serial.printf("PERF layer scale=%.2f wait_us=%u pen_us=%u halo_us=%u dual=%u\n",displayed.scale,back[7],pens[7],halo[7],sdTerrain.profileTracks().dual);
        }
        Serial.printf("PERF move scale=%.2f twist=%u samples=%u median_us=%u worst_us=%u crc=%08x\n",
            displayed.scale,twist,completed,us[7],us[14],unsigned(mapCrc(buf.get(),field::Plane)));
    }
    free(capture.saved);
}
void run(int command){
    if(!ready || splash || testOwns || tripped || lowPower || !rail || replay.active() || ecoActive ||
       bench.phase!=badge::Bench::Idle || ui.occupied() || receiverBusy() || h752::supply(battery)!=h752::Supply::Usb){
        Serial.println("PERF busy");return;}
    Serial.printf("PERF start cmd=%c core=%d cores=%u cpu=%u free=%u\n",command,xPortGetCoreID(),
        ESP.getChipCores(),getCpuFrequencyMhz(),ESP.getFreePsram());
    Serial.printf("PERF internal free=%u largest=%u\n",ESP.getFreeHeap(),ESP.getMaxAllocHeap());
    if(command=='D'){
        static unsigned seq=0;constexpr unsigned rates[]={4,10,16,20};
        mhz=rates[seq++%4];sdTerrain.profileClock(mhz*1000000);
        auto saved=badge::card::quickAtlas;badge::card::quickAtlas={};directory(false);badge::card::quickAtlas=saved;
    }else if(command=='F')directory(true);
    else if(command=='P' || command=='E'){
        auto& layer=sdTerrain.profileTracks();
        layer.dual=command=='P';motion();layer.dual=true;
    }
#ifdef H752_PAGE_CODECS
    else if(command=='C')badge::codec::trial(sdTerrain,relief);
#endif
    Serial.printf("PERF end cmd=%c free=%u\n",command,ESP.getFreePsram());
}
}
