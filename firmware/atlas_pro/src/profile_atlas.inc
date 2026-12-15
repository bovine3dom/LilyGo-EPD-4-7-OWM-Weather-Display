// SPDX-License-Identifier: GPL-3.0-only
// USB-only, read-only experiments. The probes use their own station and ride state.
void mapInput(const badge::Contacts& contacts);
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
// Compare the packed target with independent single-pixel writes. The
// nonuniform source exercises every bit, including sparse sea and land views.
void checkGround(badge::ScrollSheet sheet,uint8_t* dst){
    using namespace badge;
    MapBuf<uint8_t> pattern((uint8_t*)ps_malloc(field::Plane));if(!pattern)return;
    for(unsigned i=0;i<field::Plane;++i)pattern.get()[i]=uint8_t(i*97u^(i>>3));
    // Pick exactly representable horizontal and vertical steps (3/8, 1/2).
    // The full-map CRC also checks an arbitrary 0.45-radian rotation.
    sheet.page={0,0,8,0,1,0,0,0,0};
    Page p{0,0,5,.6f,.8f,0,0,0,0};std::memset(dst,0,field::Plane);
    if(!sheet.transform(dst,p,MapRows,pattern.get()))return;
    auto c=sheet.page.pixel({float(p.x),float(p.y)});
    auto z=p.scale/sheet.page.scale;
    float co=z*(p.ux*sheet.page.ux+p.uy*sheet.page.uy),si=z*(p.ux*sheet.page.uy-p.uy*sheet.page.ux);
    int dx=lroundf(-si*2048),dy=lroundf(co*2048);unsigned diff=0;
    for(int x=0;x<540;++x){
        int u=lroundf((c.x+(x-270)*co)*2048)+1024;
        int v=lroundf((c.y+(x-270)*si)*2048)+1024;
        auto at=[](const uint8_t* data,int i,int j){return bool(data[(539-i)*field::Stride+j/8]&(128>>(j%8)));};
        for(int y=0;y<MapRows;++y){
            int a=(u+(y-MapRows/2)*dx)>>11,b=(v+(y-MapRows/2)*dy)>>11;
            bool mask=x>=Locate.x && x<Locate.x+Locate.w && y<Locate.y+Locate.h;
            bool expected=!mask && unsigned(a)<540 && unsigned(b)<unsigned(sheet.rows) && at(pattern.get(),a,b);
            diff+=at(dst,x,y)!=expected;
        }
    }
    Serial.printf("PERF ground check pixels=%u errors=%u\n",540*MapRows,diff);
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
            auto& layer=sdTerrain.profileTracks();
            Serial.printf("PERF layer scale=%.2f wait_us=%u pen_us=%u halo_us=%u dual=%u ram=%u occupied=%u\n",
                displayed.scale,back[7],pens[7],halo[7],layer.dual,layer.internal,layer.coverage());
        }
        Serial.printf("PERF move scale=%.2f twist=%u samples=%u median_us=%u worst_us=%u crc=%08x\n",
            displayed.scale,twist,completed,us[7],us[14],unsigned(mapCrc(buf.get(),field::Plane)));
    }
    checkGround(capture,buf.get());free(capture.saved);
}
// Drive the ordinary gesture interpreter, overlay, UI queue and panel.
void touchTrial(){
    using namespace badge;
    if(!detached || manualDirty || !mapView(view) || !vectorBase || touchMap)return;
    const auto original=manualPage;
    for(int twist=0;twist<2;++twist){
        Contacts touch{};touch.n=twist?2:1;touch.id[1]=1;
        auto move=[&](int i){
            touch.p[0]={170-3*i,460-i};
            touch.p[1]={370+i,460+2*i};
            mapInput(touch);
        };
        move(0);
        uint32_t first=micros(),last=0,times[30],count=0;
        unsigned idle=0,ground=0,pen=0,halo=0;
        auto paints=work.paints;
        for(int i=1;i<=30;++i){
            while(millis()-last<32)delay(1);
            if(ui.occupied() || receiverBusy() || h752::supply(battery)!=h752::Supply::Usb)break;
            last=millis();move(i+2);
            idle+=screen.isIdle();
            uint32_t t=micros();show(last);times[count++]=micros()-t;
            auto& layer=sdTerrain.profileTracks();
            ground+=layer.groundUs;pen+=layer.penUs;halo+=layer.haloUs;
        }
        unsigned duration=micros()-first;
        auto submits=work.paints-paints;mapInput({});manualPage=original;manualDirty=true;
        if(count){
            std::sort(times,times+count);
            Serial.printf("PERF panel scale=%.2f twist=%d samples=%u frames=%u elapsed_us=%u median_us=%u worst_us=%u idle=%u ground=%u pen=%u halo=%u\n",
                original.scale,twist,count,unsigned(submits),duration,times[count/2],times[count-1],idle,
                ground/count,pen/count,halo/count);
        }
        show(millis());
        if(count!=30)break;
        delay(100);
    }
}
// Exercise both real page submissions with a temporary departure lookup.
// Leave the current train, ride log and receiver clock with the application.
void keyboard(){
    using namespace badge;
    auto& screen=stationSearch;auto& d=screen.dir;
    if(!mapView(view) || detached || touchMap || d.ready())return;
    auto before=view;
    void* m=ps_malloc(sizeof(card::RideLookup));if(!m)return;
    auto lookup=new(m) card::RideLookup;
    uint32_t first=micros();
    boardingInput({Tap::Find},millis());show(millis());
    uint32_t opened=micros()-first;
    uint16_t ids[16];auto n=d.search("london waterloo",false,ids);
    if(n){
        screen.start=ids[0];delay(750);
        first=micros();beginDestinations(millis());
        uint32_t sent=micros()-first;
        sdTerrain.beginBoard();
        bool ok=d.scan(*lookup,sdTerrain.rideFiles(),screen.start,1797418680,ridebook::Relation::Here,0);
        sdTerrain.finish(relief);
        screen.open(View::Alight);redraw=true;show(millis());
        Serial.printf("PERF keyboard from_us=%u to_us=%u results_us=%u ready=%u count=%u\n",
            opened,sent,unsigned(micros()-first),ok,screen.found);
        delay(1000);
    }
    d.close();lookup->~RideLookup();free(m);
    selectView(before);show(millis());
}
// Compare identical cameras off screen. Keep the application frame intact.
void shadeTrial(){
    using namespace badge;
    if(!mapView(view) || detached || touchMap || !sdTerrain.known)return;
    MapBuf<uint8_t> buf((uint8_t*)ps_malloc(field::Plane));if(!buf)return;
    CardInk ink{buf.get(),{faces[0],faces[1],faces[2]}};
    static unsigned i=0;
    constexpr float scales[]={40,1.6f,12,57};
    float scale=scales[i++%4];
    for(bool fast:{false,true}){
        sdTerrain.profileExtras=fast;sdTerrain.invalidate();relief.grid.cached=nullptr;
        unsigned n=0;
        for(float angle:{0.f,.44f,.78539816f,1.612f}){
            Page p{16786+int(n)*333,1325,scale,sinf(angle),cosf(angle),0,0,0,0};
            unsigned before=sdTerrain.readBytes,t=micros();
            sdTerrain.beginFrame();auto stats=sdTerrain.draw(relief,ink,p,false);sdTerrain.finish(relief);
            auto elapsed=micros()-t;
            Serial.printf("PERF shade scale=%.1f fast=%u pass=%u bytes=%u us=%u tiles=%u crc=%08x\n",
                          scale,unsigned(fast),n++,sdTerrain.readBytes-before,elapsed,stats.tiles,mapCrc(buf.get(),field::Plane));
            delay(2);
        }
    }
    scrollSheet.forget();redraw=true;
}
// One bounded page of counters, with no position fields. The decimal
// parameters are inert if the profile command is busy or unavailable.
void rideStats(){
    uint32_t started=millis(),folder=0,file=0,first=0;
    auto digits=[&](uint32_t& v,unsigned n){
        for(unsigned i=0;i<n;++i){
            while(!Serial.available()){if(millis()-started>400)return false;delay(1);}
            int c=Serial.read();if(c<'0' || c>'9')return false;
            unsigned d=c-'0';if(v>(UINT32_MAX-d)/10)return false;
            v=v*10+d;
        }
        return true;
    };
    if(!digits(folder,10) || !digits(file,5) || !digits(first,5) || !folder || !file ||
       badge::phone::radio::active || h752::supply(h752::sample())!=h752::Supply::Usb){
        Serial.println("RIDSTAT busy or invalid");return;
    }
    using Row=badge::FlightRow;
    uint32_t total=0,index=first,bad=0,shown=0,local=0,phone=0,firstFix=0,lastFix=0;
    bool ok=sdTerrain.profileRide(folder,file,[&](FIL& f){
        auto size=f_size(&f);
        if(!size || size>1024*1024 || size%sizeof(Row))return false;
        total=size/sizeof(Row);
        if(first>=total || f_lseek(&f,first*sizeof(Row))!=FR_OK || f_tell(&f)!=first*sizeof(Row))return false;
        while(index<total && index-first<4096 && shown<96 && millis()-started<1800){
            Row batch[16];UINT bytes=sizeof(Row)*std::min(16u,total-index),got=0;
            if(f_read(&f,batch,bytes,&got)!=FR_OK || got!=bytes)return false;
            for(unsigned i=0;i<bytes/sizeof(Row) && shown<96;++i,++index){
                const Row& r=batch[i];
                if(r.tag!=0x31474c52 || r.crc!=ridebook::record_crc((const uint8_t*)&r,offsetof(Row,crc))){++bad;continue;}
                if(r.kind==1){
                    if(r.flags&64)++phone;
                    else{if(!local)firstFix=r.ms;lastFix=r.ms;++local;}
                }else if(r.kind==19){
                    if(r.flags&32)
                        Serial.printf("RIDSTAT assist ms=%u id=%u flags=%u age=%u reason=%d parts=%d orbits=%d code=%d pairs=%d applied=%d sky=%u shadows=%u lost=%u\n",
                            r.ms,r.tod,r.flags,r.age,r.quality,r.speed,r.planned,r.predicted,r.course,r.delay,r.spread,r.run,r.date);
                    else Serial.printf("RIDSTAT assist ms=%u id=%u flags=%u age=%u reason=%d\n",r.ms,r.tod,r.flags,r.age,r.quality);
                    ++shown;
                }else if(r.kind==12){
                    Serial.printf("RIDSTAT eco ms=%u event=%u fixes=%u first_s=%d sleep_ms=%d gps_ms=%d capacity=%d\n",
                        r.ms,r.flags,r.tod,r.course,r.x,r.y,r.speed);++shown;
                }else if(r.kind==21 && r.listed==254 && (r.flags==3 || r.flags==4)){
                    Serial.printf("RIDSTAT start ms=%u hot=%u method=%d\n",r.ms,r.candidates,r.quality);++shown;
                }
            }
        }
        return index>first;
    });
    Serial.printf("RIDSTAT end ok=%u first=%u next=%u total=%u bad=%u lines=%u local=%u phone=%u first_fix=%u last_fix=%u\n",
        unsigned(ok),first,index,total,bad,shown,local,phone,firstFix,lastFix);
}
void run(int command){
    if(!ready || splash || testOwns || tripped || lowPower || !rail || replay.active() || ecoActive ||
       bench.phase!=badge::Bench::Idle || ui.occupied() || receiverBusy() || h752::supply(battery)!=h752::Supply::Usb){
        Serial.println("PERF busy");return;}
    Serial.printf("PERF start cmd=%c core=%d cores=%u cpu=%u free=%u\n",command,xPortGetCoreID(),
        ESP.getChipCores(),getCpuFrequencyMhz(),ESP.getFreePsram());
    Serial.printf("PERF internal free=%u largest=%u\n",ESP.getFreeHeap(),ESP.getMaxAllocHeap());
    if(command=='#')rideStats();
    else if(command=='D'){
        static unsigned seq=0;constexpr unsigned rates[]={4,10,16,20};
        mhz=rates[seq++%4];sdTerrain.profileClock(mhz*1000000);
        auto saved=badge::card::quickAtlas;badge::card::quickAtlas={};directory(false);badge::card::quickAtlas=saved;
    }else if(command=='R'){
        sdTerrain.profileExtras=false;directory(true);sdTerrain.profileExtras=true;sdTerrain.invalidate();
    }else if(command=='H')shadeTrial();
    else if(command=='F')directory(true);
    else if(command=='T')touchTrial();
    else if(command=='V')keyboard();
    else if(command=='P' || command=='E' || command=='I'){
        auto& layer=sdTerrain.profileTracks();
        layer.dual=command=='P';layer.internal=command!='E';
        motion();layer.dual=true;layer.internal=true;
    }
#ifdef H752_PAGE_CODECS
    else if(command=='C')badge::codec::trial(sdTerrain,relief);
#endif
    Serial.printf("PERF end cmd=%c free=%u\n",command,ESP.getFreePsram());
}
}
