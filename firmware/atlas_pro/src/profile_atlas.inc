// SPDX-License-Identifier: GPL-3.0-only
// USB-only, read-only experiments. The probes use their own station and ride state.
namespace profile {
unsigned mhz=4;
void directory(bool board){
    using namespace badge;
    auto mem=ps_malloc(sizeof(card::BoardDirectory));
    MapBuf<card::BoardDirectory> d;
    if(!mem)return;
    d.reset(new(mem) card::BoardDirectory);
    sdTerrain.invalidate();unsigned before=sdTerrain.starts,bytes=sdTerrain.readBytes;
    auto t=micros();sdTerrain.beginBoard();
    bool ok=sdTerrain.open(relief) && sdTerrain.timetableId() && d->begin(sdTerrain.rideFiles());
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
        unsigned us[15];unsigned completed=0;
        for(unsigned i=0;i<15;++i){
            auto p=displayed;p.x+=int((i+1)*p.scale*4);
            if(twist){float a=.03f*(i+1);p.scale*=1-.025f*i;
                p.ux=displayed.ux*cosf(a)-displayed.uy*sinf(a);
                p.uy=displayed.uy*cosf(a)+displayed.ux*sinf(a);}
            auto a=micros();ink.clear();completed+=sdTerrain.preview(capture,ink,p,MapRows);
            us[i]=micros()-a;delay(1);
        }
        std::sort(us,us+15);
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
    if(command=='D'){
        static unsigned seq=0;constexpr unsigned rates[]={4,10,16,20};
        mhz=rates[seq++%4];sdTerrain.profileClock(mhz*1000000);
        directory(false);
    }else if(command=='F')directory(true);
    else if(command=='P')motion();
    Serial.printf("PERF end cmd=%c free=%u\n",command,ESP.getFreePsram());
}
}
