// SPDX-License-Identifier: GPL-3.0-only
// Replay the application SD reader on a prepared edition. FatFs and SPI are the host boundary.
#include "../firmware/atlas_pro/src/card_terrain.h"
#include "../firmware/atlas_pro/src/card_network.h"
#include "../firmware/atlas_pro/src/rail_ribbon.h"
#include "../firmware/atlas_pro/src/flight_forecast.h"
#include "../firmware/atlas_pro/src/position_evidence.h"
#include "../firmware/atlas_pro/src/card_calls.h"
#include "../firmware/atlas_pro/src/journey_playback.h"
#include "../firmware/atlas_pro/src/journey_choice.h"
#include "../firmware/atlas_pro/src/journey_stations.h"
#include "../firmware/atlas_pro/src/card_skyline.h"
#include "../firmware/atlas_pro/src/card_turn.h"
#include "../firmware/atlas_pro/src/phone_fusion.h"
#include "../firmware/atlas_pro/src/phone_assist.h"
#include "../firmware/atlas_pro/src/endurance.h"
#include "../firmware/atlas_pro/src/badge_clock.h"
#include "../firmware/atlas_pro/src/boarding_screen.h"
#include "../firmware/atlas_pro/src/ride_fix.h"
#include "../firmware/atlas_pro/src/gps_replay.h"
#include "portrait_preview.h"
#include "../firmware/atlas_pro/src/endurance_map.h"
#include <cassert>
#include <ctime>
#include <fstream>
#include <iostream>
#include <vector>
using namespace badge;
using namespace badge::card;
static TerrainCard atlas;
static Terrain dem;
static Book book;
static RideLookup lookup;
static unsigned checkSnapshot(CardPassage& path,const MapEstimate& e){
    FlightRow h,rows[FlightForecast::Rows];h.boot=22;h.utc=1797000000;h.ms=100;h.tod=212;
    FlightForecast::routes(h,path,&e);
    auto n=FlightForecast::encode(rows,h,&e);
    auto& head=rows[0];
    assert(n>1 && head.kind==24 && head.run && unsigned(head.groups)+1==n);
    assert(head.x==lroundf(e.pose.p.x) && head.y==lroundf(e.pose.p.y));
    assert(bool(head.flags&2)==e.density()->partial && bool(head.flags&8)==e.scheduleOnly);
    assert(unsigned(h.line)==(e.queried?path.branches():0u));
    float mass[MapAxes::Slots]{},total=0;
    bool area=e.axes.area<e.density()->n;
    for(unsigned i=1;i<n;++i){
        auto& r=rows[i];auto bytes=reinterpret_cast<const uint8_t*>(&r);
        assert(r.kind==25 && r.sigma==i-1 && r.groups==head.groups && r.listed>0 && r.listed<=4);
        if(r.flags==2){
            assert(i+1==n && h.line>2 && r.listed==h.line-2);
            for(unsigned j=0;j<r.listed;++j){
                uint32_t key[2];memcpy(key,bytes+16+8*j,8);
                auto expected=path.branch(j+2).trip.selected;
                assert(key[0]==uint32_t(expected.run) && key[1]==expected.date);
            }
            continue;
        }
        for(unsigned j=0;j<r.listed;++j){
            float v[3];memcpy(v,bytes+16+j*sizeof v,sizeof v);
            unsigned id=bytes[64+j];
            if(id==255 && area)id=MapAxes::Rails;
            else assert(id<=field::BeamSize);
            assert(std::isfinite(v[0]) && std::isfinite(v[1]) && v[2]>0);
            mass[id]+=v[2];total+=v[2];
        }
    }
    assert(fabsf(total-1)<.0001f);
    auto id=[&](unsigned j)->unsigned{
        return e.axes.plane(j)?MapAxes::Rails:!h.line?j:e.axes.local(j)?h.line:e.axes.origin[j].id;
    };
    if(h.line){
        assert(head.sigma==(e.axes.localEnd?2:1)+(area?6:0));
        assert(h.station==uint32_t(path.branch(0).trip.selected.run));
        assert(unsigned(head.course)==(e.axes.onFoot?255:id(0)));
        if(h.line>=2)assert(h.chain==path.branch(1).trip.selected.run);
    }
    for(unsigned i=0;i<e.density()->n;++i)
        mass[id(i)]-=e.density()->paths[i].mass/e.density()->total;
    for(float left:mass)assert(fabsf(left)<.0001f);
    return n*sizeof(FlightRow);
}
// Fixture values belong to the imported timetable, never to the router.
// The December release moves the Paris departure and changes UK trip labels.
struct Fixture {
    int parisMinute,ukDay;
    unsigned london,enterprise;
    const char *parisClock,*tl,*sw,*xc,*connolly;
};
static constexpr Fixture october{2,10,85,2,"09:02","TL2867","SW1629","XC1020","Dublin Connolly"};
static constexpr Fixture december{12,16,84,1,"09:12","TL286700","SW162900","XC102000","Connolly"};
static Fixture feed=october;
static std::string output;
static int64_t stamp(int hour,int minute,int day=10,int month=12,int year=2026){
    tm t{};t.tm_hour=hour;t.tm_min=minute;t.tm_mday=day;t.tm_mon=month-1;t.tm_year=year-1900;return timegm(&t);
}
static void end(){atlas.finish(dem);assert(!SPI.active && !opens && mounts==atlas.starts);}
static std::vector<uint8_t> data(const std::string& path){std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
static void forecastCamera(){
    Page page{200,500,2,0,1,0,0,0,0};
    for(bool terrain:{false,true}){
        page.scale=terrain?40:2;
        field::Pose pose{worldAt(page,270,240+100/page.scale),{0,1},25,0,field::Tracked};
        auto along=[&](uint32_t t,field::Pose& next){next=pose;next.p.y+=t*.025f;return true;};
        NextCamera n;
        assert(n.plan(page,pose,terrain,UINT32_MAX-2000,44,along));
        assert(n.current(2000,page,44) && !n.current(2000,page,45) && !n.current(10000,page,44));
        auto other=page;other.ux=.02f;assert(!n.current(2000,other,44));
        field::Pose turn,later;along(4020,turn);along(29020,later);
        auto ideal=followPage(turn,later.p,terrain,&page);
        assert(n.fits(ideal,turn.p));
        ideal.ux=1;ideal.uy=0;assert(!n.fits(ideal,turn.p));
        assert(!n.plan(page,pose,terrain,0,0,[](uint32_t,field::Pose&){return false;}));
        pose.v=0;assert(!n.plan(page,pose,terrain,0,0,along));
    }
}
static void maps(const char* label,double lat,double lon){
    auto centre=book.project(lon,lat);Page p{int32_t(centre.x),int32_t(centre.y),3,0,1,0,0,0,0};
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    auto paint=[&](){
        atlas.beginFrame();assert(atlas.open(dem));
        auto stats=atlas.draw(dem,ink,p,false);
        end();assert(stats.tiles && stats.names && stats.lines);
    };
    auto bytes=atlas.readBytes;paint();auto cold=atlas.readBytes-bytes;auto first=fb;
    auto starts=mounts;bytes=atlas.readBytes;
    paint();assert(first==fb && mounts==starts && bytes==atlas.readBytes);
    // Keep the clean terrain, but replace every label and the return control
    // when the journey or touch mode changes under a fixed camera.
    ServiceLabels labels{};labels.stops[0]={worldAt(p,230,450),"Platform"};
    auto hits=atlas.hits();atlas.beginFrame();
    auto labelled=atlas.draw(dem,ink,p,true,labels);end();
    assert(labelled.calls && first!=fb && atlas.hits()==hits && mounts==starts);
    atlas.beginFrame();atlas.draw(dem,ink,p,false);end();
    assert(first==fb && atlas.hits()==hits && mounts==starts);
    auto next=p;next.y+=300;next.ux=.28f;next.uy=.96f;
    // A cancelled or unfinished frame must leave the visible cache intact.
    assert(atlas.beginNext(dem,p));atlas.cancelNext();atlas.prepare(dem,next);end();
    assert(!atlas.promote(next));
    assert(atlas.beginNext(dem,p));atlas.prepare(dem,next);end();
    assert(atlas.prepared(next) && !atlas.promote(p));
    auto stagedHits=atlas.hits();starts=mounts;
    atlas.beginFrame();atlas.draw(dem,ink,p,false);end();
    assert(first==fb && atlas.hits()==stagedHits && mounts==starts);
    assert(atlas.promote(next) && !atlas.promote(next));
    labels.stops[0]={worldAt(next,230,450),"Platform"};
    atlas.beginFrame();auto stage=atlas.draw(dem,ink,next,false,labels);end();
    auto complete=fb;assert(stage.calls && stage.lines && atlas.hits()==stagedHits && mounts==starts);
    atlas.discardNext();atlas.beginFrame();atlas.draw(dem,ink,p,false);end();
    assert(first==fb);atlas.beginFrame();atlas.draw(dem,ink,next,false,labels);end();
    assert(complete==fb);
    bytes=atlas.readBytes;p.y+=300;paint();unsigned nearby=atlas.readBytes-bytes;
    p.y-=300;paint();assert(first==fb);
    preview::save(fb.data(),output,label);
    printf("%s: %u cold bytes, 0 warm, %u at +300 m, %u further sessions\n",label,cold,nearby,mounts-starts);
}
static void railZoom(){
    namespace t=field::tiles;
    // Compare the solid-line shortcut to the original dot pattern in all
    // octants, across packed byte boundaries, for both ink colours.
    for(bool black:{false,true})for(int width:{1,2,3}){
        std::vector<uint8_t> fast(field::Plane,black?0:255),reference=fast;
        CardInk a{fast.data(),{}},b{reference.data(),{}};SheetInk test{a},old{b};
        for(int i=0;i<320;++i){
            int x=1+(i*53)%538,y=1+(i*137)%918,u=1+(i*89)%538,v=1+(i*211)%918;
            test.segment({float(x),float(y)},{float(u),float(v)},width,0,black);
            int dx=abs(u-x),dy=-abs(v-y),sx=u>x?1:-1,sy=v>y?1:-1,err=dx+dy;
            for(;;){
                old.dot(x,y,black);
                if(width>=2){old.dot(x+1,y,black);old.dot(x,y+1,black);}
                if(width==3){old.dot(x-1,y,black);old.dot(x,y-1,black);}
                if(x==u && y==v)break;
                int twice=2*err;
                if(twice>=dy){err+=dy;x+=sx;}
                if(twice<=dx){err+=dx;y+=sy;}
            }
        }
        assert(fast==reference);
    }
    // A diagonal crosses the four-way corner of adjacent patches. Its neighbour
    // bits occupy different words and rows, including bit 31.
    auto area=t::tile(1140,830,4);
    RailSketch sketch;assert(sketch.begin({area.w,area.s,area.e-1,area.n-1},0));
    uint32_t first[32]{},second[32]{};
    for(int i=0;i<32;++i)first[i]=second[i]=1u<<i;
    sketch.put(t::tile(2280,1660,2),(const uint8_t*)first);
    sketch.put(t::tile(2281,1661,2),(const uint8_t*)second);
    unsigned n=0;field::V last{};
    sketch.strokes([&](field::V a,field::V b){
        if(a.x>b.x)std::swap(a,b);
        if(n)assert(field::norm(a-last)<.1f);
        assert(a.x<b.x && a.y<b.y);last=b;++n;
    });
    assert(n==64);

    CardTracks rails;std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    for(auto up:{field::V{0,1},field::V{.6f,.8f}}){
        // Dense stations overwhelmed the old 9,000-row cap even on the live map.
        for(float scale:{1.6f,5.43f,12.f,56.77f,184.f,349.9f,350.f,515.f,850.f}){
            auto centre=scale<5?book.project(8.54,47.378):book.project(-.12613,51.5314);
            Page page{int32_t(centre.x),int32_t(centre.y),scale,up.x,up.y,0,0,0,0};
            atlas.beginFrame();assert(atlas.open(dem));auto track=atlas.trackFile();
            auto rd=[&](uint32_t pg,uint8_t* out){return track.get(4096*pg,out,4096);};
            ink.clear();assert(rails.draw(ink,page,track.len,rd,true) && rails.strokes());
            if(scale==5.43f){
                // Pinch, turn, then pinch again before the release redraw. All samples
                // for this smaller viewport are already in the first vector layer.
                ScrollSheet sheet;sheet.capture(fb.data(),page,MapRows,false);
                auto q=page;q.scale*=1.5f;ink.clear();assert(rails.preview(sheet,ink,q,MapRows));
                sheet.capture(fb.data(),q,MapRows,true);q.scale=page.scale*.5f;q.ux=0;q.uy=1;
                auto bytes=atlas.readBytes;ink.clear();assert(rails.preview(sheet,ink,q,MapRows));
                assert(atlas.readBytes==bytes);
                auto pinch=fb;CardTracks fresh;ink.clear();assert(fresh.draw(ink,q,track.len,rd) && fresh.level==-1);
                SheetInk{ink}.locator();assert(fb==pinch);free(sheet.saved);
            }
            if(scale<=12)assert(rails.level==-1);
            if(scale>=184)assert(rails.level==(scale<350?0:1));
            unsigned pixels=0;for(auto b:fb)pixels+=__builtin_popcount(b);
            assert(pixels>100 && pixels<85000);
            if(scale==12 || scale==850){
                std::fill(fb.begin(),fb.end(),0x55);auto before=fb;unsigned fail=rails.pages-1;
                auto interrupted=[&](uint32_t pg,uint8_t* out){return fail-- && rd(pg,out);};
                assert(!rails.draw(ink,page,track.len,interrupted,true) && before==fb && !rails.strokes());
            }
            end();
        }
    }
}
#ifdef H752_SD_FAST
static void paintedMaps(){
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    for(float scale:{1.6f,6.f,12.f,40.f,57.f}){
        std::vector<uint8_t> reference;
        unsigned original=0;
        for(auto mode:{Sidecar::Missing,Sidecar::IndexFault,Sidecar::BlockFault,Sidecar::Good}){
            sidecar=mode;atlas.invalidate();dem.grid.cached=nullptr;paintBytes=0;
            unsigned initial=atlas.readBytes;
            size_t pos=0;
            for(float angle:{0.f,.44f,.78539816f,1.612f}){
                Page page{16786+int(pos/field::Plane)*333,1325,scale,sinf(angle),cosf(angle),0,0,0,0};
                atlas.beginFrame();auto stats=atlas.draw(dem,ink,page,false);end();
                assert(atlas.known && stats.tiles && stats.lines);
                if(mode==Sidecar::Missing)reference.insert(reference.end(),fb.begin(),fb.end());
                else assert(std::equal(fb.begin(),fb.end(),reference.begin()+pos));
                pos+=fb.size();
            }
            if(mode==Sidecar::Missing)original=atlas.readBytes-initial;
            if(mode==Sidecar::Good){
                if(!paintBytes)assert(original==atlas.readBytes-initial);
                printf("PAINT %.1f raw=%u packed=%u paint=%u identical=%zu\n",
                       scale,original,atlas.readBytes-initial,paintBytes,pos/field::Plane);
            }
        }
    }
    atlas.invalidate();
}
#endif
static void terrain(){
    // Same camera as the original Walensee visual reference. Every layer must come from the SD edition.
    Page page{16786,1325,40,.9991540313f,-.0411237851f,70000,2,0,0};
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    assert(book.sources(fb.data()));preview::save(fb.data(),output,"sources");
    auto bytes=atlas.readBytes;
    atlas.beginFrame();auto s=atlas.draw(dem,ink,page,false);end();
    printf("Walensee: %u lines, %u names, %u summits, %u contours, %u water segments, %u bytes\n",
           s.lines,s.names,s.summits,s.contours,s.water,atlas.readBytes-bytes);
    preview::save(fb.data(),output,"walensee-same-camera");
    LabelFrames labels;ServiceLabels service;service.protect=&labels;service.header=eco::Header;
    atlas.beginFrame();atlas.draw(dem,ink,page,false,service);end();
    for(unsigned i=0;i<labels.n;++i)assert(labels.rects[i].y>=eco::Header);
    WorldZones tz;eco::Snapshot shot{{true},1797551880,-1,tz,600000};
    char t[6];shot.label(t,600000);assert(!strcmp(t,"00:08"));
    shot.header(ink,true,false);
    unsigned marks=shot.trail(ink,page,labels,MapRows-TripRows,{16786,1325},[](uint32_t dt,field::Pose& f){
        f.p={16786+dt*.02f,1325};return true;
    });
    assert(marks<=2);preview::save(fb.data(),output,"endurance-clock");
    LabelFrames blank;
    assert(shot.trail(ink,page,blank,MapRows-TripRows,{16786,1325},[](uint32_t dt,field::Pose& f){
        f.p={16786+dt*.02f,1325};return true;
    })==2);
    assert(!shot.trail(ink,page,blank,MapRows-TripRows,{16786,1325},[](uint32_t,field::Pose& f){
        f.p={16786,1325};return true;
    }));
    assert(s.lines && s.names && s.summits && s.contours && s.water && s.tiles);
}
static void platforms(){
    struct Platform {const char* title;double lat,lon;};
    for(auto at:{Platform{"nice",43.70456,7.26190},{"paris-nord",48.88095,2.35531},
                 {"st-pancras",51.53142,-.12613},{"waterloo",51.50209,-.11383},{"portsmouth",50.79823,-1.08965},
                 {"luzern",47.05018,8.31018},{"walensee",47.11355,9.21568}}){
        auto pos=book.project(at.lon,at.lat);
        Network net;net.observe({1,pos,{},8,true,0});atlas.beginFrame();assert(net.refresh(1000,atlas.trackFile()));end();
        auto count=mounts;field::Pose snap;
        assert(net.predict(1,snap) && snap.edge>=0 && field::norm(snap.p-pos)<55 && count==mounts);
        maps(at.title,at.lat,at.lon);
    }
}
static void supplements(){
    auto files=atlas.rideFiles();
    if(!files.refs->curves[1].bytes)return;
    for(unsigned source=1;source<RideRefs::Tables;++source){
        assert(files.refs->curves[source].bytes && files.refs->context[source].bytes);
        atlas.beginBoard();assert(lookup.begin(files));
        auto& ref=files.refs->times[source];MapBytes f;
        assert(files.open(files.ctx,1,ref,f));uint8_t header[4096];assert(f.get(0,header,sizeof(header)));
        unsigned first=sd::le32(header+76),n=sd::le32(header+88),stride=(sd::le32(header+100)+7)/8;
        unsigned calendar=sd::le32(header+104+5*12);
        CardPassage path;CardTrain train;
        for(unsigned j=0;j<20 && !path.ready();++j){
            sd::Hit h{{j,int32_t(first)},0,0};
            assert(lookup.journey(source,h,[&](auto& card,sd::Run run,int64_t){
                unsigned day=0;
                for(;day<n;++day){
                    unsigned at=day*stride+run.mask/8;
                    uint8_t bits;
                    if(!f.get(4096*(calendar+at/4080)+12+at%4080,&bits,1))return false;
                    if(bits&(1<<(run.mask%8)))break;
                }
                if(day==n || !card.dated(card.dayZero(first+day)))return false;
                h.key.day=first+day;
                return true;
            }));
            if(!lookup.board(source,h,train) || !train.departure)continue;
            path.prepare(files,lookup,train,true,true);
        }
        end();
        assert(path.ready() && path.active().context.ready() && train.source==source);
        assert(unsigned(path.active().trip.selected.run)>>26==source);
        ridebook::StationHint h;
        h.utcMs=train.departure*1000;h.at=1000;h.observed=train.departure;
        h.delay=ridebook::DelayBand::choose(0);h.relation=ridebook::Relation::Here;
        assert(path.seed(h));auto m=mounts;
        MapEstimate marker;ridebook::PositionDensity law;
        assert(path.position(marker,law,60000) && marker.visible() && law.n && marker.scheduleOnly && mounts==m);
        printf("Supplement %u: %s (%s > %s), %u resident calls\n",
               source,train.label,train.here.name,train.next.name,path.active().plan().n);
    }
}
static void stations(){
    sd::StationRide ride;TrainPage page;CardTrain pick;bool manual=false;
    auto query=[&](std::initializer_list<sd::Observation> obs,unsigned total,const char* title){
        auto bytes=atlas.readBytes;atlas.beginFrame();assert(lookup.begin(atlas.rideFiles()));
        assert(ride.restore(obs.begin(),obs.size()));assert(lookup.near(*obs.begin())==sd::Status::Ok);
        assert(lookup.find(ride,page,pick,manual));end();
        printf("%s: %u candidates, %s -> %s (%d min), %u bytes\n",title,page.total,pick.label,pick.next.name,pick.minutes(),atlas.readBytes-bytes);
        assert(page.n && (total==0 || page.total==total));
    };
    using E=sd::Event;
    query({{4583210,903180,stamp(10,13,13),E::Arrival},{4580900,907230,stamp(10,21,13),E::Arrival}},5,"Chiasso - Como");
    assert(!strcmp(pick.label,"S10 25117") && pick.minutes()==7 && !strcmp(pick.next.name,"Como Camerlata"));
    assert(pick.next.utc>stamp(10,14,13) && pick.next.utc<stamp(10,30,13));
    query({{4705018,831018,stamp(14,6,12),E::Departure},{4672734,818426,stamp(15,22,12),E::Departure}},2,"Brünig");
    assert(!strcmp(pick.label,"LIX 2930") && !strcmp(pick.next.name,"Brienz") && pick.next.utc==stamp(15,33,12));
    if(atlas.rideFiles().refs->times[4].bytes){
        struct Direct{const char* number;int dh,dm,ah,am;unsigned matches=1;};
        const Direct regional[]={{"RV 3356",4,22,7,3},{"RV 3350",5,1,8,3,2},{"RV 3368",10,43,13,12,2},
            {"RV 3372",12,43,15,3},{"RV 3376",14,43,17,2},{"RV 3380",16,43,19,3},{"RV 3384",18,43,21,3}};
        for(auto t:regional){
            query({{4441620,892090,stamp(t.dh,t.dm,13),E::Departure},{4379250,760960,stamp(t.ah,t.am,13),E::Arrival}},t.matches,"Liguria");
            assert(page.table==4 && !strcmp(pick.label,t.number) && !pick.minutes());
        }
    }
    query({{5577434,-201097,stamp(11,32,feed.ukDay),E::Arrival},{5595200,-318830,stamp(12,19,feed.ukDay),E::Arrival}},1,"East Coast");
    assert(!strcmp(pick.label,feed.xc) && !pick.next.utc);
    query({{5418866,-636253,stamp(10,59,feed.ukDay),E::Arrival},{5400114,-641252,stamp(11,19,feed.ukDay),E::Arrival},{5371200,-633550,stamp(11,43,feed.ukDay),E::Arrival}},feed.enterprise,"Enterprise");
    assert(pick.minutes()==7 && !strncmp(pick.next.name,feed.connolly,strlen(feed.connolly)));
    query({{5153100,-12600,stamp(12,5,feed.ukDay),E::Present}},feed.london,"London");
    assert(page.n==12 && page.more());auto after=page.trains[11].match;auto first=pick.match.at.key;
    atlas.beginFrame();assert(lookup.begin(atlas.rideFiles()));
    assert(lookup.find(ride,page,pick,manual,0,&after) && page.skipped==12 && page.n==12);
    assert(sd::same(first,pick.match.at.key));pick=page.trains[5];manual=true;auto wanted=pick.match.at.key;
    assert(lookup.find(ride,page,pick,manual,0) && manual && sd::same(wanted,pick.match.at.key));
    assert(page.total==1 && page.status==sd::Status::Ok);
    sd::Observation elsewhere{5395830,-109300,stamp(12,0,2,2,2031),E::Present};
    assert(ride.restore(&elsewhere,1) && lookup.find(ride,page,pick,manual,0));
    assert(page.total==1 && sd::same(wanted,pick.match.at.key) && page.status!=sd::Status::Ok);end();
    manual=false;
    query({{5395830,-109300,stamp(12,0,2,2,2031),E::Present}},0,"York");
    assert(page.table==1 && pick.usual());
    if(atlas.rideFiles().refs->curves[1].bytes){
        atlas.beginBoard();CardPassage path;
        for(unsigned i=0;i<page.n && !path.ready();++i)path.prepare(atlas.rideFiles(),lookup,page.trains[i],true);
        end();assert(path.ready() && path.active().context.ready());
    }
}
static CardJourney journey;
static WorldZones zones;
namespace binding {
auto& sdTerrain=atlas;auto& relief=dem;
field::V receiverCentre;
bool detached=false,redraw=false,hasFix=true,touchMap=false,sdOnly=false;
Navigation nav;View& view=nav.view;View pickerParent=View::Rail;unsigned pickerEdition=0;
ridebook::Timetable timetable;ridebook::PickerEnds ends;ridebook::RideSession trip;
struct Playback {bool running=false;bool active(){return running;}} replay;
struct Ui {
    bool occupied(){return false;}
    void load(bool){}
    bool leavingSearch(){return false;}
    bool type=false;
    struct Keys {uint8_t keys[3];unsigned edits;};
    Keys takeEdits(){
        if(!type || !SPI.active)return {};
        type=false;return {{18,27,18},3}; // l, backspace, l
    }
} ui;
bool serviceReceiver(){return true;}
bool serviceTimetable(){return true;}
#include "../firmware/atlas_pro/src/card_device.inc"
GpsClock gpsClock;ZoneLatch zone;
void scanTrains(uint32_t,unsigned&,bool){}
void flightEvent(uint32_t,uint8_t){}
void selectView(View v){nav.enter(v);}
#include "../firmware/atlas_pro/src/boarding_device.inc"
static unsigned earlyKeyboards=0,partialEdits=0;
void show(uint32_t){
    auto& screen=stationSearch;
    assert(view==View::Alight && screen.pending && !screen.count(view));
    if(SPI.active){assert(!strcmp(screen.text,"l"));++partialEdits;}
    else{assert(!screen.text[0]);++earlyKeyboards;}
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    screen.paint(ink,view,0);preview::save(fb.data(),output,SPI.active?"to-typing":"to-wait");
    redraw=false;
}
static void keyboard(){
    if(!sdTerrain.rideFiles().refs->keyboard.bytes)return;
    sdOnly=true;hasFix=false;view=View::Trains;cardPicker=true;
    assert(allocateJourney());cardRide->reset();
    auto input=[](Tap tap,unsigned i=0){
        boardingInput({tap,i},0,[]()->int64_t{return 1000000*stamp(8,feed.parisMinute-2,16);});
        assert(!SPI.active && !opens);
    };
    auto& screen=stationSearch;
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    auto type=[&](const char* q,const char* file){
        auto m=mounts;
        for(auto c=q;*c;++c){
            auto k=strchr(screen.Letters,*c);assert(k);
            input(Tap::Key,k-screen.Letters);
        }
        assert(screen.found && mounts==m);
        screen.paint(ink,view,0);preview::save(fb.data(),output,file);
        assert(mounts==m);
    };
    input(Tap::Find);assert(view==View::Board);
    type("paris nord","from-paris");
    auto before=earlyKeyboards,started=partialEdits;
    fakeMsStep=1;ui.type=true;
    input(Tap::Result);assert(view==View::Alight && gpsClock.known);
    fakeMsStep=0;
    assert(partialEdits==started+1 && !strcmp(screen.text,"l") && !atlas.service);
    assert(earlyKeyboards==before+1 && !screen.pending && screen.count(view) && redraw);
    type("ondon","to-london");
    input(Tap::Result);assert(view==View::Departures);
    screen.paint(ink,view,0);preview::save(fb.data(),output,"services");
    assert(screen.count(view) && !strcmp(screen.dir.rows[0].train,"9015"));
    input(Tap::Result);
    assert(view==View::Rail && !screen.dir.ready() && timedPath() && cardRide->manual);
    MapEstimate e;ridebook::PositionDensity law;
    auto m=mounts;
    assert(cardPosition(e,law,600000) && e.scheduleOnly && e.visible() && e.train.point.speed>0);
    assert(!hasFix && !cardRide->visits() && !cardRide->stops.n && mounts==m);
    CallSheet sheet;
    sdTerrain.beginFrame();assert(sheet.load(*cardRide,sdTerrain.rideFiles(),600000,0));sdTerrain.finish(relief);
    assert(sheet.count()==2 && sheet.buttons()==2);
    m=mounts;
    sheet.paint(ink,*cardRide,zones,600000);preview::save(fb.data(),output,"calls-london");
    assert(mounts==m && cardRide->times.at(1).arrival && !cardRide->times.at(1).departure);
    auto chosenRun=cardRide->choice;
    assert(cardRide->select(1,600000) && !timedPath());
    assert(!cardRide->manual && !cardRide->hasWork() && !cardRide->stops.n && !hasFix);
    // Reopen the explicitly selected service from a clean journey.
    // The full station interval must survive, even without any GPS history.
    assert(sheet.count()==2);
    auto& files=sdTerrain;auto& j=*cardRide;
    auto runBefore=std::string(files.timetableId());assert(!runBefore.empty());
    auto one=[&](const history::Input& e,bool expect=true){
        j.reset();j.bind(files.timetableId());
        files.beginFrame();bool partial=false;
        bool ok=RecordedChoice::apply(j,files.rideFiles(),e,partial);
        files.finish(relief);
        assert(ok==expect && !partial && j.manual==expect);
        if(ok)assert(j.choice.match.at.key.run==e.choice.run && j.choice.source==e.choice.table);
        return ok;
    };
    history::Input a{};a.kind=history::Input::Rider;a.flags=17;a.when=600000;
    a.utc=stamp(8,feed.parisMinute-2,16);a.age=0;
    auto edition=ridebook::record_crc((const uint8_t*)runBefore.data(),64);
    a.choice.edition=edition;a.choice.relation=int(ridebook::Relation::Here);a.choice.sequence=0;
    a.choice.until=150;a.choice.left=16384;
    a.choice.run=chosenRun.match.at.key.run;a.choice.day=chosenRun.match.at.key.day;
    a.choice.table=chosenRun.source;a.choice.sequence=chosenRun.match.at.seq;
    one(a);assert(j.passage.ready() && j.passage.active().trip.hint.delay.hi==150);
    a.choice.edition^=1;one(a,false);
    // Resolve only passenger calls. Check the boarding call and an early
    // change of trains on an intermediate platform, including a passing row.
    history::Leg leg;leg.utc=340;leg.until=540;
    history::Bookends::Calls bounds;
    bounds.visit(0,100,120,leg);bounds.visit(2,300,330,leg);
    bounds.visit(3,515,550,leg);bounds.visit(4,700,745,leg);
    assert(bounds.board==2 && bounds.boardTime==330 && bounds.alight==3 && bounds.alightTime==515);
    leg.sequence=0;bounds={};bounds.visit(0,100,120,leg);bounds.visit(2,300,330,leg);
    assert(bounds.board==0 && bounds.alight==2);
    history::Edges picked;FlightRow pin;pin.kind=4;pin.flags=1;pin.ms=600000;pin.utc=a.utc;
    pin.station=a.choice.run;pin.date=a.choice.day;pin.line=-3-a.choice.table;pin.tod=a.choice.sequence;
    pin.course=int16_t(edition>>16);pin.spread=edition;picked.add(pin);
    auto later=pin;later.kind=2;later.utc=chosenRun.to.utc+7200;later.ms+=1000*(later.utc-pin.utc);picked.add(later);
    auto resolve=[&](const history::Edges& input,uint32_t id){
        files.beginFrame();assert(lookup.begin(files.rideFiles()));
        auto win=history::Bookends::resolve(input,lookup,id);files.finish(relief);return win;
    };
    assert(!resolve(picked,edition^1).valid());
    auto clip=resolve(picked,edition);assert(clip.valid());
    assert(!strcmp(clip.from.name,chosenRun.from.name) && !strcmp(clip.to.name,chosenRun.to.name));
    assert(clip.from.utc==chosenRun.from.utc && clip.to.utc==chosenRun.to.utc && clip.to.tick<later.ms);
    // Optionally check service selections from a private archive on the same edition.
    if(auto path=std::getenv("LILY_TEST_PICKS")){
        std::ifstream in(path);assert(in);
        unsigned flags,source,run,day,tick,utc,age,count=0;int delay,relation;
        while(in>>flags>>source>>run>>day>>tick>>utc>>age>>delay>>relation){
            history::Input row{};row.kind=history::Input::Rider;row.flags=flags;row.when=tick;row.utc=utc;row.age=age;
            auto& k=row.choice;k.table=source;k.run=run;k.day=day;k.delay=delay;k.relation=relation;
            one(row);++count;
            assert(j.passage.ready() && (!(flags&16) || j.passage.active().trip.fromCall()));
            printf("Recorded selection: %s (%u calls)\n",j.choice.label,j.choice.run.count);
        }
        assert(count);
    }
    if(auto path=std::getenv("LILY_TEST_EDGES")){
        history::Edges log;std::ifstream input(path,std::ios::binary);assert(input);
        FlightRow row;while(input.read((char*)&row,sizeof(row)))log.add(row);
        auto w=resolve(log,edition);assert(w.valid());
        assert(w.from.tick!=log.begin && w.to.tick!=log.end);
        printf("Station replay: %s %u @ %u to %s %u @ %u (%u s)\n",w.from.name,w.from.utc,w.from.tick,
               w.to.name,w.to.utc,w.to.tick,w.to.utc-w.from.utc);
        history::Timeline clock;clock.window(w);history::Inputs decode;history::Input e;
        input.clear();input.seekg(0);unsigned primed=0,played=0,choices=0;
        while(input.read((char*)&row,sizeof(row)) && !clock.finished){
            if(!decode.read(row,e))continue;
            if(!clock.started)clock.start(0,e.when);
            while(!clock.due(e) && !clock.finished){
                assert(clock.tick==w.from.tick && !clock.priming);
                printf("Visible start %u UTC after %u earlier events\n",clock.utc(),primed);
                clock.skip=history::Timeline::NextTrain;
            }
            if(clock.finished)break;
            if(clock.priming){++primed;continue;}
            assert(e.when-w.from.tick<=w.to.tick-w.from.tick);++played;
            if(e.kind==history::Input::Rider && (e.flags&1))++choices;
            clock.skip=history::Timeline::NextTrain;
        }
        assert(primed && played && choices && clock.finished && clock.tick==w.to.tick);
        printf("Visible end %u UTC after %u events, %u train selections\n",clock.utc(),played,choices);
    }
    cardRide.reset();hasFix=true;sdOnly=cardPicker=false;
    puts("Touch: Paris to London before a first fix, no card reads while typing or projecting");
}
static void replayRide(const std::string& assets){
    auto trace=data(assets+"/replay.bin");
    GpsReplay rx;assert(rx.open(trace.data(),trace.size()));
    assert(allocateJourney());sdOnly=replay.running=true;hasFix=false;
    view=View::Rail;trip={};
    constexpr uint32_t first=2123;
    rx.start(first);Nmea parser;FixBatch batch;EpochTicks ticks;RideEpochs epochs;
    auto& j=*cardRide;unsigned version=0,poses=0,timed=0,missing=0;
    field::V last{};float coast=0;sd::Key matched{};int unique=-1;
    auto record=[](const RideReading& r){
        r.record(timetable,trip,-1,nullptr);cardObserve(r,false);
    };
    for(uint32_t sec=0;!rx.ended(first+sec*1000);++sec){
        uint32_t now=first+sec*1000;rx.poll(now,parser,batch);bool got=false;
        batch.deliver(now,ticks,[&](const NavFix& f,uint32_t at){
            assert(!got && f.unixSeconds==rx.utc(now));hasFix=got=true;
            receiverCentre=book.project(f.lon,f.lat);
            auto r=rideReading(f,at,receiverCentre,{},-1);float theta=f.course*.01745329252f;
            r.course={sinf(theta),cosf(theta)};epochs.push(r,record);
        });
        if(!got)++missing;
        epochs.drain(now,record);trip.idle(epochs.observedThrough(now));cardWork(now);
        assert(!SPI.active && !opens && !j.error && !j.manual);
        if(version!=j.revision){
            char label[66];j.footer(label,zones,now);
            auto key=j.choice.match.at.key;
            printf("Replay +%u s: %s (%u visits, %u candidates, %u:%u:%d seq %u/%u)\n",sec,label,
                   j.visits(),j.list.total,j.page.table,key.run,key.day,j.choice.match.at.seq,j.choice.run.count);
            if(j.list.total==1){
                if(unique<0){unique=sec;matched=key;assert(strstr(j.choice.label,"12341"));}
                assert(j.page.table==0 && sd::same(key,matched));
            }
            version=j.revision;
        }
        MapEstimate e;ridebook::PositionDensity law;
        if(cardPosition(e,law,now)){
            assert(e.visible() && law.n && law.total>0);++poses;
            checkSnapshot(j.passage,e);
            if(e.train.point.ok){
                ++timed;
                // A short stand cannot turn a few minutes of delay into
                // hours by projecting near-zero launch speed to the next call.
                assert(std::abs(e.train.point.delay)<900);
            }
            if(sec==0 || sec==40){
                // The first measured course can already suggest trains.
                // Also inspect the underlying graph without any timetable.
                if(!sec){
                    assert(e.queried && j.list.total>1 && !j.visits());
                    e={};assert(e.network(law,*cardNet,now*.001f,"card-track"));
                    checkSnapshot(j.passage,e);
                }
                assert(e.axes.trace && e.queried==(sec==40));
                if(sec)assert(j.list.total>1 && e.axes.graph==&j.passage && e.train.point.ok);
                PositionEvidence evidence;ridebook::RailFusion empty;
                evidence.read(timetable,trip,empty,{},now,e.train,e.source,e.loc.s,false,false,&law,&e.axes);
                if(!sec){
                    // Two nearby tracks lead. The resident graph can also
                    // retain weaker projections outside the old strip.
                    assert(law.n>=2 && law.n<=field::BeamSize && evidence.profiles.count==law.n);
                    assert(law.paths[0].mass+law.paths[1].mass>.9f*law.total);
                }else assert(evidence.span()<10000);
                float sum=0;
                for(unsigned k=0;k<evidence.profiles.count;++k)for(int col=-59;col<=59;++col)
                    sum+=evidence.column(k,col,evidence.span()/59);
                assert(fabsf(sum-1)<.0001f);
                std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
                const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
                for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
                drawEvidence(ink,evidence,trip,timetable,now,0,true,0,parser.used,parser.view);
                preview::save(fb.data(),output,sec?"evidence-running":"evidence-parallel");
                if(sec){
                    history::Timeline clock;clock.start(1000,now);clock.stamp=rx.utc(now);clock.datedAt=now;
                    auto press=[&](HitRect box){return hit(View::Playback,box.x+box.w/2,box.y+box.h/2,0,0);};
                    for(unsigned k=0;k<7;++k){
                        auto t=press(playbackKey(k));assert(t.tap==Tap::Seek && t.i==k);
                        history::playKey(clock,t);if(k<5)assert(clock.rate==k);
                    }
                    assert(clock.skip==history::Timeline::NextTrain);
                    history::playKey(clock,press(callButton(1)));assert(clock.paused && !clock.skip);
                    history::controls(ink,clock,234,7539,10,1);
                    preview::save(fb.data(),output,"playback");
                    auto loading=clock;loading.priming=true;loading.paused=false;
                    loading.leadTick=5746;loading.firstTick=40077253;loading.tick=39700000;
                    assert(loading.progress()==99);
                    history::controls(ink,loading,15828,6158,0,0);
                    preview::save(fb.data(),output,"playback-opening");
                    clock.finished=true;history::playKey(clock,press(playbackKey(6)));
                    assert(!clock.skip && clock.finished);
                    clock.finished=false;clock.error=true;history::playKey(clock,press(playbackKey(5)));
                    assert(!clock.skip && clock.error);
                }
            }
            if(sec==360){
                CallSheet sheet;
                auto load=[&](int direction){
                    sdTerrain.beginFrame();assert(sheet.load(j,sdTerrain.rideFiles(),now,direction));sdTerrain.finish(relief);
                };
                load(0);assert(sheet.count()>7 && sheet.offset()>0);
                assert(hit(View::Trip,345,50,0,j.hasCalls()).tap==Tap::Calls);
                assert(hit(View::Calls,266,898,0,sheet.buttons()).tap==Tap::CallPage);
                std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
                const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
                for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
                auto m=mounts;
                sheet.paint(ink,j,zones,now);preview::save(fb.data(),output,"station-calls");
                char line[66];j.footer(line,zones,now);assert(strstr(line," / ") && strlen(line)<=63);
                assert(mounts==m);
                auto k=j.times.first+j.times.next;
                auto pair=j.times.at(k);assert(pair.arrival && pair.departure>=pair.arrival);
                assert(pair.departure>=j.passage.call(j.times.next).departure);
                while(sheet.buttons()&1)load(-1);
                assert(!sheet.offset());
                while(sheet.buttons()&4)load(1);
                assert(sheet.offset()+7==sheet.count());
            }
            if(sec==112)last=e.pose.p;
            if(sec==132)coast=field::norm(e.pose.p-last);
        }
    }
    printf("Walensee SD ride: %u poses, %u timetable, %u missing, %.1f m coast, %u stops\n",
           poses,timed,missing,coast,j.stops.n);
    for(unsigned i=0;i<j.stops.n;++i)
        printf("Replay stop %s: %u s\n",j.stops.names[i],unsigned(j.stops.visits[i].observed_ms()/1000));
    assert(!parser.bad && parser.fixes==1233 && missing==46 && poses==parser.fixes+missing && coast>100);
    assert(j.stops.n==6 && j.list.total==1 && unique>=0 && unique<=300 && timed>950);
    // The vehicle changes its public number at the join. Keep one dated identity.
    assert(strstr(j.choice.label,"11448") && !strcmp(j.stops.names[5],"Sargans"));
    assert(!strcmp(j.stops.names[0],"Murg") && j.stops.visits[0].observed_ms()>=20000);
    // Repeated badge fixes at a stand locate X+B. An independent
    // phone fix can resolve the receiver bias without moving the clock.
    {
        Connection a;
        RideReading r{};r.sigma=6;r.kmh=0;r.tick=1000;r.raw={20,0};
        for(int i=0;i<300;++i){r.tick+=1000;a.observe(r);}
        assert(a.stationary(r.tick)>.7f && a.cross<0 && a.variance>25);
        assert(a.variance+a.biasVariance+2*a.cross<a.variance);
        auto before=a.variance;
        auto at=r.tick;r.tick-=1000;r.raw.x=0;r.fromPhone=true;
        a.observe(r);
        assert(a.epoch==at && a.centre.x<10 && a.bias.x>5 && a.variance<before);
        r.tick=at;r.raw.x=20;r.fromPhone=false;r.kmh=54;r.course={1,0};
        for(int i=0;i<12;++i){
            r.tick+=1000;r.raw.x+=15;a.observe(r);
            assert(a.variance*a.biasVariance+.001f>=a.cross*a.cross);
        }
        assert(a.stationary(r.tick)<.01f && a.velocity.x>14);
        assert(a.growth(600)>a.growth(60));
        Connection clear,broad;
        r.fromPhone=true;clear.observe(r);
        r.uncertainty={field::MotionQuality::encode(5),field::MotionQuality::encode(100)};
        broad.observe(r);
        assert(broad.velocity.x>0 && broad.velocity.x<clear.velocity.x && broad.growth(60)>clear.growth(60));
    }
    // A transfer can start beside a platform and continue on a ferry.
    // Real receiver records survive; the rail graph and dwell list stay still.
    uint32_t t=first+1300000;j.changeMode(t);assert(j.connection.active && !j.passage.ready() && !j.page.n);
    assert(hit(View::Trains,255,780,0,3,true).tap==Tap::Connection);
    assert(hit(View::Trains,255,780,0,3,false).tap==Tap::None);
    auto m=mounts;auto walk=j.connection.latest;assert(j.connection.located);walk.tick=t+60000;
    walk.sigma=9;walk.raw.x+=500;walk.kmh=5;walk.course={1,0};
    cardObserve(walk,false);cardWork(walk.tick);
    MapEstimate pedestrian;ridebook::PositionDensity off;
    assert(cardPosition(pedestrian,off,walk.tick) && pedestrian.axes.onFoot && pedestrian.visible());
    assert(field::norm(pedestrian.pose.p-walk.raw)<15 && !j.hasWork() && j.stops.n==6 && mounts==m);
    auto spread=pedestrian.train.positionSpread;
    assert(cardPosition(pedestrian,off,walk.tick+30000) && pedestrian.train.positionSpread>spread);
    char footer[66];j.footer(footer,zones,walk.tick);assert(!strcmp(footer,"Between trains  /  Resume matching"));
    assert(j.connection.elapsed(t+85000)==85000);
    // A provider location can refine the walk. A retry from the cache,
    // even with a revised UTC, has zero extra effect.
    ProviderLocation network{1800000000314LL,walk.tick+3000,7564,
        int32_t(lround(RailChart::latitude(walk.raw)*1e7)),int32_t(lround(RailChart::longitude(walk.raw)*1e7))+9000,120,false};
    auto centre=j.connection.centre;
    assert(cardProvider(network,walk.tick+5000));
    assert(j.connection.centre.x>centre.x && j.connection.centre.x<centre.x+15 && j.connection.velocity.x>0);
    network.cached=true;network.utcMs+=300;
    assert(!cardProvider(network,walk.tick+12000));
    network.sample+=4000;network.utcMs+=4000;network.tick-=1000;
    auto lastTick=j.connection.latest.tick;
    assert(cardProvider(network,walk.tick+13000) && j.connection.latest.tick==lastTick);
    assert(!j.visits() && j.stops.n==6 && mounts==m);
    assert(j.connection.haveReading && j.connection.latest.tick==walk.tick && j.connection.epoch==lastTick+3000);
    // One differential range can localise the rider along one axis.
    // The width on the unconstrained axis and the growth clock survive.
    auto priorWidth=j.connection.variance;
    auto c=j.connection.centre;auto origin=j.connection.epoch;
    assert(j.connection.condition(origin,2,[&](field::V p){return expf(-.01f*(p.x-c.x-15)*(p.x-c.x-15));}));
    assert(j.connection.centre.x>c.x && j.connection.variance>=priorWidth && j.connection.epoch==origin);
    assert(j.connection.latest.tick==walk.tick);
    assert(j.select(1,t+100000) && !j.connection.active && j.connection.elapsed(t+200000)==100000 && !j.visits());
    assert(!j.providers.available() && !cardProvider(network,t+100001));
    sdOnly=replay.running=awayFromTable=awayFromGraph=false;hasFix=true;
    cardRide.reset();cardNet.reset();trip={};
}
// The first Pixel exchange delivered a 38 m radius observation 2.2 s old.
// Repeat that timing on a station and by the sea. Both need a posterior.
// In both cases the measured camera centre survives.
static void singlePhoneFix(){
    sdOnly=hasFix=true;view=View::Phone;
    for(bool station:{false,true}){
        NavFix f{};f.sigma=38;f.hasPrecision=true;
        f.lon=station?-.1411:-.1485;f.lat=station?50.8288:50.8183;
        f.unixSeconds=stamp(12,5,feed.ukDay);f.utc=f.unixSeconds%86400*1000;
        receiverCentre=book.project(f.lon,f.lat);
        auto r=rideReading(f,60000,receiverCentre,{},-1);r.fromPhone=true;
        unsigned readings=0;
        auto record=[&](const RideReading& obs){
            assert(obs.fromPhone && obs.tick==60000 && !std::isfinite(obs.kmh));
            ++readings;cardObserve(obs,false);
        };
        RideEpochs epochs;epochs.push(r,record);epochs.finish(record);assert(readings==1);
        cardWork(62202);assert(europeanTrack() && cardNet && !cardNet->due(62202));
        MapEstimate e;ridebook::PositionDensity law;
        assert(cardPosition(e,law,63810) && e.visible());
        checkSnapshot(cardRide->passage,e);
        assert(e.axes.area<law.n);
        if(!station){
            assert(e.axes.onFoot && field::norm(e.pose.p-receiverCentre)<1);
            assert(!e.train.point.ok && !cardRide->manual);
        }else{
            // The local graph supports a train without a timetable.
            assert(!e.axes.onFoot && e.axes.trace && law.n>1);
            assert(!timedPath() && !e.train.point.ok && law.paths[0].key.run<0);
            assert(field::norm(e.pose.p-receiverCentre)<65 && e.density()==&law);
            // A packet straddles the anchor: one old block, half of the
            // second and all of the third. Delivery and a retry are RAM-only.
            cardNet->searchMotion(true);
            phone::RollingBatch block;block.count=3;block.end=64500;block.phoneEnd=15000;
            block.request=37;std::fill_n(block.scores,3,100);
            auto opened=mounts;auto rail=automaticRailMass();
            assert(cardRolling(block)==6 && !cardRide->rollGraph(*cardNet));
            block.end+=90;++block.request;
            assert(!cardRolling(block) && mounts==opened && !cardRide->visits() && rail==automaticRailMass());
            cardNet->searchMotion(false);cardNet->searchMotion(true);
            assert(cardRide->rollGraph(*cardNet) && !cardRide->rollGraph(*cardNet));
            cardRide->changeMode(68000);
            block.phoneEnd+=15000;block.end+=15000;
            assert(!cardRolling(block));
            cardRide->changeMode(81000);
            assert(!cardRide->rollGraph(*cardNet));
            // A selected train with an unreadable route may never acquire
            // an unrelated marker or a camera prediction from the graph.
            cardRide->manual=true;field::Pose ahead;
            assert(!timedPath() && !cardPosition(e,law,63810) && !e.visible() && !cardAhead(ahead,63810));
        }
        assert(field::norm(receiverCentre-r.raw)==0);
        cardNet.reset();cardRide.reset();awayFromGraph=awayFromTable=false;
    }
    sdOnly=false;view=View::Rail;
    puts("Single 38 m phone fix: Brighton station acquired, seafront kept the camera centre only.");
}
static void exercise(){
    view=View::Rail;
    RideEpochs epochs;
    auto sample=[&](unsigned sec,float speed,bool field=false){
        NavFix f{};f.lat=51.531+std::max(0,int(sec)-71)*.000036;f.lon=-.126;f.unixSeconds=stamp(12,5,feed.ukDay)+sec;f.utc=(f.unixSeconds%86400)*1000;
        f.hasSpeed=true;f.speed=speed;receiverCentre=book.project(f.lon,f.lat);
        auto now=30000+1000*sec;
        auto r=rideReading(f,now,receiverCentre,field?Location{30,1,1}:Location{},-1);
        epochs.push(r,[&](RideReading obs){cardObserve(obs,field);});cardWork(now);
        assert(!SPI.active && !opens);
    };
    auto prior=mounts;
    for(int i=0;i<30;++i)sample(i,0,true);
    assert(mounts==prior && !cardNet && !cardRide && !europeanTimes());
    sample(30,0);assert(europeanTrack() && europeanTimes() && cardNet && cardRide);
    for(int i=31;i<=38;++i)sample(i,0);
    field::Pose snap;assert(cardNet->predict(68,snap));
    {
        auto opened=mounts;
        ridebook::PositionDensity law;MapEstimate position;
        assert(position.network(law,*cardNet,68,"card-track") && position.visible());
        assert(field::norm(position.pose.p-snap.p)<1 && position.density()==&law);
        std::vector<uint8_t> base(field::Plane),fb(field::Plane);
        auto camera=followPage(position.pose,snap.p,false,nullptr);
        auto wrong=[](float){assert(false);return field::Pose{};};
        assert(drawRibbon(fb.data(),base.data(),camera,{},false,MapRows,law,0,wrong,&position.axes));
        assert(mounts==opened && !opens && fb!=base);
    }
    auto& j=*cardRide;assert(j.visits()==1 && j.page.total>12 && j.stops.n==1 && j.stops.visits[0].observed_ms()==8000);
    // Change an automatic service at the same platform. The graph already
    // has the last measurement and can draw while the next lookup is pending.
    auto m0=mounts;
    assert(j.select(0,68000) && j.page.total>12 && !j.stops.transferred);
    assert(!j.select(j.rows(),68000) && !j.stops.transferred);
    assert(j.select(1,68001) && j.stops.transferred && !j.manual && !j.passage.ready());
    assert(j.visits()==1 && !j.page.n && j.hasWork() && j.stops.n==1 && mounts==m0);
    MapEstimate e;ridebook::PositionDensity law;
    assert(cardPosition(e,law,68001) && e.visible() && e.density()==&law && field::norm(e.pose.p-snap.p)<1);
    cardWork(68001);
    assert(j.choice.presence && j.page.total>12 && j.stops.n==1);
    view=View::Trains;cardPicker=true;j.gap();
    assert(!j.select(j.rows()-1,90000));cardWork(90000);
    assert(pickerEdition && j.page.skipped==12 && j.select(3,90500));
    assert(mapStops({},-1).stops[0].name && j.manual);
    cardWork(90500); // The selection can preload one onward curve.
    auto warm=mounts;
    for(int i=61;i<=70;++i)sample(i,0);
    assert(mounts==warm && j.stops.n==1 && j.stops.visits[0].observed_ms()==17000);
    sample(71,4);sample(72,4);
    assert(!j.stops.visits[0].departure_seen);
    for(int i=73;i<=76;++i)sample(i,4);
    assert(j.stops.visits[0].departure_seen && j.stops.visits[0].observed_ms()==18000 && !j.stops.visits[0].arrival_seen);
    replay.running=true;assert(!europeanTimes() && !europeanTrack());replay.running=false;
    assert(j.select(1,106100) && !j.manual && !j.hasWork() && !j.visits());
    assert(j.stops.n==1 && j.stops.visits[0].observed_ms()==18000);
    j.reset();assert(!j.stops.n && !j.manual && !j.list.n && !j.stops.transferred);sample(77,5,true);
    assert(!europeanTrack() && !europeanTimes());
    Page preview{};assert(previewAtlas(preview) && preview.scale==3 && !j.visits());
    auto m=mounts;assert(previewAtlas(preview) && mounts==m && !j.visits() && !europeanTimes());
    puts("Measured epochs: field bypass, London snap, picker during a gap, 18 s observed dwell, departure and reset passed");

    // The departure is on the embedded map. The receiver reaches the card-only map later.
    // Send measured epochs through the real handoff and require zero card starts at the origin.
    view=View::Rail;cardPicker=false;cardRide.reset();auto originMounts=mounts;
    auto departure=stamp(18,0,15);
    auto send=[&](int lat,int lon,int64_t utc,float speed,bool embedded){
        uint32_t now=uint32_t(utc-departure+180)*1000;
        NavFix f{};f.lat=lat*1e-5;f.lon=lon*1e-5;f.unixSeconds=utc;f.utc=(utc%86400)*1000;
        f.hasSpeed=true;f.speed=speed;receiverCentre=book.project(f.lon,f.lat);
        trip.place.id=embedded && !speed?1:0;
        auto r=rideReading(f,now,receiverCentre,embedded?Location{30,1,1}:Location{},-1);
        epochs.push(r,[&](RideReading obs){cardObserve(obs,embedded);});cardWork(now);
        assert(!SPI.active && !opens);
    };
    for(int s=-15;s<=5;++s)send(4370456+std::max(0,s)*5,726190,departure+s,s<0?0:5,true);
    assert(cardRide && cardRide->visits()==1 && !cardRide->hasWork() && !europeanTimes());
    assert(cardRide->stops.visits[0].departure_seen && mounts==originMounts);
    send(4368000,720000,departure+240,25,false);
    cardWork(421000);
    assert(europeanTimes() && !cardRide->error && cardRide->visits()==1);
    assert(!strcmp(cardRide->choice.label,"5772") && !cardRide->choice.minutes() && !cardRide->choice.presence);
    cardRide->gap();
    for(int s=-1;s<=8;++s)send(4329620,540659,stamp(20,30,15)+s,s<0?8:0,false);
    assert(cardRide->visits()==2 && cardRide->page.total==1 && !strcmp(cardRide->choice.label,"5772"));
    assert(cardRide->choice.next.utc==stamp(5,55,16) && cardRide->stops.n==2);
    char desc[66];cardRide->footer(desc,zones,uint32_t(stamp(20,30,15)+8-departure+180)*1000);
    // The local timetable remains 06:55. At an observed stop the footer
    // now shows that platform's release rather than tomorrow's arrival.
    auto& next=cardRide->choice.next;char shown[6];GpsClock{true}.format(shown,next.utc,zones.offset(zones.locate(next.lat*1e-5,next.lon*1e-5),next.utc));
    assert(!strcmp(shown,"06:55") && strstr(desc,"5772 @ Marseille Blancarde  21:30 / ~21:32"));
    printf("Flash -> SD with zero SD starts at origin: %s\n",desc);
    cardRide->reset();assert(cardRide->buffering() && !cardRide->visits());
}
}
// Check independently chosen points on each corridor, then send two moving receiver epochs
// through the bounded, in-memory route reader after the card is closed.
static void pointSignals(phone::PhoneFusion&,CardPassage&,unsigned,float,ridebook::pixel::RangeObservation* pair=nullptr);
static void inferredPassage(const CardTrain& t,unsigned lowKm,unsigned highKm,
                            std::initializer_list<sd::CurvePosition> via){
    atlas.beginFrame();auto files=atlas.rideFiles();assert(lookup.begin(files));
    MapBytes f;assert(files.open(files.ctx,2,files.refs->curves[0],f));
    uint8_t header[8],extension[4];assert(f.get(0,header,sizeof(header)));
    auto tables=sd::le16(header+6);assert(tables==5 || tables==7);
    assert(f.get(84+12*tables,extension,sizeof(extension)));
    if(memcmp(extension,"OSM1",4)){assert(tables==5);end();return;}
    uint8_t ed[32],id[32],flags;assert(lookup.identity(0,ed,id));
    auto get=[&](uint32_t pg,uint8_t* out){return f.get(pg*4096,out,4096);};
    sd::RouteCard pc;sd::CurveLeg leg;assert(pc.open(get,f.len,ed,id));
    assert(pc.leg(get,t.run,t.match.at.seq,leg,flags)==sd::PathStatus::Ok && leg.inferred());
    auto len=leg.lengthCm();assert(len>=lowKm*100000 && len<=highKm*100000);
    sd::CurveVertex retained[4097];assert(pc.retain(get,leg,retained));
    CardPassage passage;passage.prepare(files,lookup,t,true);assert(passage.ready() && passage.inferred());
    assert(passage.branches()==1+unsigned(leg.paired()));
    assert(pc.annotated()==(tables==7));
    if(pc.annotated()){
        auto& b=passage.active();auto& cover=b.profile.portals();
        assert(cover.count(0) && !cover.count(1));
        assert(cover.span(0,cover.count(0)-1).hi==b.plan().stop(b.plan().n-1).chain);
        printf("Track %s: %u speed knots, %u cover spans\n",t.label,b.tt.limits?b.tt.limits->forward.count:0,cover.count(0));
    }
    sd::CurveLeg other;sd::CurveVertex extra[4097];
    auto& trial=binding::cardRide->passage;
    if(!strcmp(t.label,feed.tl))trial.prepare(files,lookup,t,true);
    if(leg.paired()){
        assert(pc.alternative(get,leg,other) && pc.retain(get,other,extra));
        trial.prepare(files,lookup,t,true);assert(trial.branches()==2);
        float prior=other.lengthCm()==len?.5f:pc.shorterPrior();
        if(other.lengthCm()<len)prior=1-prior;
        printf("Pair %s %.1f / %.1f km; primary prior %.4f\n",t.label,len*.00001,other.lengthCm()*.00001,prior);
        assert(fabsf(passage.primaryWeight()-prior)<.0001f);
    }
    end();auto starts=mounts;unsigned previous=0;
    auto offline=[](uint32_t,uint8_t*){assert(false);return false;};
    std::vector<uint32_t> checkpoints;
    for(auto waypoint:via){
        sd::LocatedFix p;
        auto found=pc.locateFix(offline,leg,waypoint,0,len,350,p);
        if(found!=sd::FixStatus::Ok)printf("Missed corridor %s at %d,%d: %u\n",t.label,waypoint.latE6,waypoint.lonE6,unsigned(found));
        assert(found==sd::FixStatus::Ok && p.progressCm>previous);
        previous=p.progressCm;checkpoints.push_back(previous);
    }
    int64_t seconds=t.next.utc-t.departure;assert(seconds>0);
    if(leg.paired()){
        // Use the common track, then lose the receiver. Both paths must
        // appear in the distribution with the original relative mass.
        binding::cardRide->manual=true;
        float prior=trial.primaryWeight();int64_t shared=30;
        for(;shared<seconds-30;shared+=30){
            sd::CurvePosition xy;sd::LocatedFix match;
            assert(pc.position(offline,leg,len*shared/seconds,xy)==sd::PathStatus::Ok);
            if(pc.locateFix(offline,other,xy,0,other.lengthCm(),40,match)==sd::FixStatus::Ok && match.lateralMetres<10)break;
        }
        assert(shared<seconds-30);
        for(int j=0;j<2;++j){
            sd::CurvePosition xy;
            assert(pc.position(offline,leg,len*(shared+j)/seconds,xy)==sd::PathStatus::Ok);
            trial.observe({int32_t(lround(xy.latE6*.1)),int32_t(lround(xy.lonE6*.1)),t.departure+shared+j,
                           unsigned(1000*j),float(len*.036/seconds),8});
        }
        ridebook::PositionDensity law;MapEstimate marker;
        assert(binding::timedPath() && binding::cardPosition(marker,law,1000));
        assert(marker.train.point.ok && marker.density()==&law && marker.queried);
        assert(binding::cardPosition(marker,law,31000) && marker.density()==&law);
        assert(law.n==2 && fabsf(law.paths[0].mass-std::max(prior,1-prior))<.001f);
        assert(field::norm(marker.axes.at(0,law.paths[0].chain).p-marker.pose.p)<.1f);
        printf("Shared %s: %.3f / %.3f at 30 s, card offline\n",t.label,law.paths[0].mass,law.paths[1].mass);
        // Sample both map axes until the tracks separate. Repeated
        // rendering during this gap must preserve the branch weights.
        float widest=0;
        for(int64_t age=60;age<seconds-shared;age+=60){
            MapEstimate gap;
            assert(binding::cardPosition(gap,law,1000+1000*age) && law.n==2);
            auto first=gap.axes.at(0,law.paths[0].chain),second=gap.axes.at(1,law.paths[1].chain);
            widest=std::max(widest,field::norm(first.p-second.p));
            assert(field::norm(first.p-gap.pose.p)<.1f && trial.primaryWeight()==prior);
        }
        assert(widest>900 && mounts==starts);
        printf("Split %s: %.1f km maximum separation, unchanged weights\n",t.label,widest*.001);
        // Continue on a section that only the second path can explain.
        // Neither receiver epoch can read the card. A repeated lookup keeps the odds.
        int64_t dt=shared+30;
        for(;dt<seconds-30;dt+=30){
            sd::CurvePosition xy;sd::LocatedFix miss;
            assert(pc.position(offline,other,other.lengthCm()*dt/seconds,xy)==sd::PathStatus::Ok);
            if(pc.locateFix(offline,leg,xy,0,len,40,miss)==sd::FixStatus::NoMatch && miss.lateralMetres>900)break;
        }
        assert(dt<seconds-30);
        for(int j=0;j<2;++j,++dt){
            sd::CurvePosition xy;
            assert(pc.position(offline,other,other.lengthCm()*dt/seconds,xy)==sd::PathStatus::Ok);
            trial.observe({int32_t(lround(xy.latE6*.1)),int32_t(lround(xy.lonE6*.1)),t.departure+dt+300,
                           unsigned(1000*j),float(other.lengthCm()*.036/seconds),8});
        }
        float weight=trial.primaryWeight();auto estimate=trial.forecast(1000);
        assert(weight<.25f && estimate.ok && estimate.delay>0);
        trial.prepare(files,lookup,t,true);
        assert(trial.primaryWeight()==weight && mounts==starts);
        MapEstimate after;
        assert(binding::cardPosition(after,law,121000) && after.axes.origin[0].id==1);
        assert(law.n==2 && fabsf(law.paths[1].mass-weight)<.001f);
        assert(after.train.point.delay==trial.forecast(121000).delay);
        assert(!strcmp(after.source,"card-route") && after.visible());
        field::Pose ahead;assert(binding::cardAhead(ahead,121000));
        assert(field::norm(ahead.p-after.pose.p)>100);
        std::vector<uint8_t> base(field::Plane),fb(field::Plane);
        auto camera=followPage(after.pose,ahead.p,false,nullptr);
        auto wrong=[](float){assert(false);return field::Pose{};};
        assert(drawRibbon(fb.data(),base.data(),camera,{},false,MapRows,law,0,wrong,&after.axes)>0);
        printf("Alternate %s: %.3f, %+d s, card offline\n",t.label,1-weight,estimate.delay);
        MapEstimate endOfLeg;
        assert(binding::cardPosition(endOfLeg,law,1000+2000*seconds));
        assert(endOfLeg.hollow() && endOfLeg.train.pastEnd && endOfLeg.pose.v==0);
        binding::cardRide->reset();assert(!trial.ready());
    }
    auto plan=passage.active().plan();
    assert(plan.n>=2 && plan.dep(0)==t.departure && plan.publishedArr(1)==t.next.utc);
    auto profile=plan.profile(0);
    for(int j=0;j<2;++j){
        auto dt=seconds/2+j;auto sim=profile.at(dt);sd::CurvePosition xy;
        assert(pc.position(offline,leg,uint32_t(sim.metres*100),xy)==sd::PathStatus::Ok);
        passage.observe({int32_t(lround(xy.latE6*.1)),int32_t(lround(xy.lonE6*.1)),t.departure+dt+300,
                         unsigned(1000*j),sim.mps*3.6f,8});
        // One fix suffices, and the timed path already owns the marker.
        MapEstimate marker;ridebook::PositionDensity law;
        assert(passage.position(marker,law,1000*j) && marker.train.point.ok);
        assert(fabsf(marker.train.point.chain-sim.metres)<25);
        assert(field::norm(marker.pose.p-RailChart::fine(xy.lonE6,xy.latE6))<5);
    }
    auto origin=passage.forecast(1000),coast=passage.forecast(121000),arrived=passage.forecast(1000+2000*seconds);
    printf("Forecast %s: %u calls, lag %+d s, speed %.1f -> %.1f m/s, next %d\n",t.label,plan.n,origin.delay,origin.speed,coast.speed,arrived.next);
    assert(origin.ok && abs(origin.delay-300)<=5 && coast.ok && arrived.ok && mounts==starts);
    assert(coast.chain>origin.chain+100);
    if(plan.n==2)assert(arrived.speed==0 && fabsf(arrived.chain-len*.01f)<1);
    else assert(arrived.next>1);
    if(seconds>900)assert(coast.speed>0 && coast.chain>origin.chain+1000);
    if(!strcmp(t.label,feed.tl)){
        // The phone saw the train behind our prediction one second ago.
        // Its UTC matches a badge epoch. The median must be free to move
        // backwards without replaying dwell or rolling back the trip clock.
        {
            auto& b=passage.active();
            auto at=b.anchor.at;auto measured=b.trip.lastAt;auto elapsed=b.trip.meter.elapsed_ms;
            auto before=passage.forecast(1000);
            auto earlier=profile.at(seconds/2);
            sd::CurvePosition xy;
            assert(pc.position(offline,leg,uint32_t((earlier.metres-30)*100),xy)==sd::PathStatus::Ok);
            sd::ReceiverEpoch late{int32_t(lround(xy.latE6*.1)),int32_t(lround(xy.lonE6*.1)),
                t.departure+seconds/2+300,0,earlier.mps*3.6f,6,true,0,true};
            passage.observe(late);
            auto after=passage.forecast(1000);
            printf("Delayed phone: %.2f -> %.2f m, same trip clock %u ms\n",before.chain,after.chain,measured);
            assert(after.ok && after.chain<before.chain-.2f && b.anchor.at==at &&
                   b.trip.lastAt==measured && b.trip.meter.elapsed_ms==elapsed);
            auto changed=passage.revision();
            passage.observe(late);assert(changed==passage.revision() && passage.forecast(1000).chain==after.chain);
            ridebook::PositionDensity updated;MapEstimate e;
            assert(passage.position(e,updated,1000) && e.train.point.chain==after.chain);
            assert(fabsf(updated.median()-after.chain)<.01f);
            // Code observations can be older still: orbit assembly can
            // finish many seconds after a newer receiver position.
            phone::PhoneFusion phone;
            pointSignals(phone,passage,0,earlier.metres-40);
            assert(phone.ranges(passage,0,-1));
            auto revised=passage.forecast(1000);
            assert(revised.ok && revised.chain<after.chain && b.anchor.at==at);
            phone::Sky sky;sky.at=500;
            ridebook::RailRadio receiver;
            assert(phone.survey(passage,sky,receiver) && !phone.survey(passage,sky,receiver));
            assert(!receiver.surface().looks); // sky predates the current anchor
            assert(b.trip.lastAt==measured && b.trip.meter.elapsed_ms==elapsed);
            printf("Delayed codes: %.2f -> %.2f m; delayed sky counted once\n",after.chain,revised.chain);
        }
        // A fix before the published departure, then no receiver for
        // an entire leg. Check every phase, including the extreme tail.
        assert(plan.n>2 && plan.dep(1)>plan.arr(1));
        sd::CurvePosition xy;assert(pc.position(offline,leg,len,xy)==sd::PathStatus::Ok);
        auto& b=trial.active();
        sd::CurvePosition start;assert(pc.position(offline,leg,0,start)==sd::PathStatus::Ok);
        trial.observe({int32_t(lround(start.latE6*.1)),int32_t(lround(start.lonE6*.1)),plan.dep(0)-15,10000,0,6});
        for(unsigned ms:{10000u,20000u,24999u}){
            auto u=b.query(ms);assert(u.valid() && u.estimate.point.platform);
            for(unsigned j=0;j<u.density->n;++j)assert(u.density->paths[j].high==0);
        }
        // A broad, offset phone fix during a known timetable hold
        // changes the joint weights without fabricating a platform visit.
        auto before=b.trip.revision;
        trial.observe({int32_t(lround(start.latE6*.1))+270,int32_t(lround(start.lonE6*.1)),
                       plan.dep(0)-10,15000,0,ridebook::PositionNoise::android(300)});
        assert(b.trip.revision>before && b.trip.joint.at==15000 && b.anchor.at==10000);
        assert(!b.trip.meter.visit_count && b.query(15000).estimate.point.platform);
        // A predicted stand creates no dwell record. Reacquire during
        // the second dwell and check the onward call.
        uint32_t tick=10000+1000*(plan.dep(1)-plan.dep(0));
        auto predicted=trial.forecast(tick);
        assert(predicted.ok && predicted.chain<=plan.stop(1).chain);
        trial.observe({int32_t(lround(xy.latE6*.1)),int32_t(lround(xy.lonE6*.1)),plan.dep(1)-15,tick,0,6});
        auto f=trial.forecast(tick);
        assert(f.ok && f.platform && f.next==2 && !strcmp(trial.stop(f.next)->name,"City Thameslink"));
        assert(mounts==starts && !b.trip.meter.visit_count);
        // The same physical rail returns through London later on the loop.
        // A second pass must win even if it is more than 150 m along the
        // timetable axis from the first and both are within the GPS strip.
        unsigned k=2;while(k+1<plan.n && strcmp(trial.stop(k)->name,"Farringdon"))++k;
        assert(k+1<plan.n && plan.dep(k)-plan.dep(1)>3600);
        auto back=b.plan().profile(k).at(60);
        sd::CurvePosition again;
        assert(pc.position(offline,leg,len/2,again)==sd::PathStatus::Ok);
        auto tick2=tick+uint32_t(plan.dep(k)-plan.dep(1)+120)*1000;
        trial.observe({int32_t(lround(again.latE6*.1)),int32_t(lround(again.lonE6*.1)),
                       plan.dep(k)+105,tick2,back.mps*3.6f,8});
        assert(b.anchor.at==tick2 && b.anchor.fix.chain>plan.stop(k).chain &&
               b.anchor.fix.chain<plan.stop(k+1).chain && mounts==starts);
        trial.clear();
    }
    // Follow 9015 from the last French checkpoint to the first British
    // checkpoint. Exercise the real map estimator for every missing second.
    if(!strcmp(t.label,"9015")){
        assert(checkpoints.size()==5);
        auto entry=checkpoints[2],exit=checkpoints[3];
        auto elapsed=seconds*entry/len;
        assert(exit>entry+4800000 && exit<entry+8000000);
        for(int j=0;j<2;++j){
            sd::CurvePosition xy;
            assert(pc.position(offline,leg,entry-4400*(1-j),xy)==sd::PathStatus::Ok);
            passage.observe({int32_t(lround(xy.latE6*.1)),int32_t(lround(xy.lonE6*.1)),
                              t.departure+elapsed+300+j,unsigned(4000+1000*j),158.4f,8});
        }
        assert(passage.forecast(5000).ok);
        ridebook::PositionDensity law;
        auto& branch=passage.active();auto& map=branch.profile.portals();
        ridebook::RailPortals::Span bore{};
        if(pc.annotated()){
            for(unsigned i=0;i<map.count(0);++i){
                auto s=map.span(0,i);
                if(s.kind==ridebook::RailPortals::Bore && s.hi-s.lo>bore.hi-bore.lo)bore=s;
            }
            assert(branch.tt.limits && bore.hi-bore.lo>47000 && bore.lo>entry*.01f && bore.hi<exit*.01f);
        }
        if(pc.annotated()){
            // Use the firmware binding, including its late SD association of a receiver tick.
            auto& j=*binding::cardRide;j.reset();j.manual=true;
            atlas.beginFrame();j.passage.prepare(atlas.rideFiles(),lookup,t,true);end();starts=mounts;
            auto& path=j.passage.active();
            auto measured=branch.anchor;
            path.anchor=measured;path.trip.started=true;
            uint32_t when=measured.at+600000;MapEstimate marker;
            assert(binding::cardPosition(marker,law,when));
            eco::Scene s;s.model=true;s.call=marker.train.point.next;s.chain=marker.train.point.chain;
            s.sigma=marker.train.positionSpread;s.dir=marker.train.point.dir;
            s.mps=marker.pose.v;s.speedSigma=marker.train.speedSpread;
            eco::Policy policy;policy.observe(measured.at,measured.sigma,-1,-1,false);
            assert(binding::cardEndurance(s,policy,when) && s.run==branch.trip.selected.run && s.trusted);
            assert(s.tunnel.bore && !s.open && s.tunnel.lo==bore.lo && s.tunnel.hi==bore.hi);
            assert(policy.fixChain==measured.measured() && eco::shelter(s,s.sigma)>60000);
            // At the centre of the Channel Tunnel the mapped posterior
            // supplies virtually zero training time for the carriage.
            assert(j.passage.openTrack(when,{})<.01f);
            assert(!j.passage.openTrack(measured.at-1,{}));
            policy.fixAt++;assert(binding::cardEndurance(s,policy,when) && policy.fixChain<0);
            // The broad running prior can reach a portal even in mid-tunnel.
            // Compare each delayed fix with its measurement-order control,
            // both with a neutral report and with genuine contrast.
            auto tick=when-30000;
            auto p=j.passage.forecast(tick);
            sd::CurvePosition xy;
            assert(p.ok && pc.position(offline,leg,uint32_t(p.chain*100),xy)==sd::PathStatus::Ok);
            sd::ReceiverEpoch late{int32_t(lround(xy.latE6*.1)),int32_t(lround(xy.lonE6*.1)),
                measured.fix.utc+(tick-measured.at)/1000,tick,p.speed*3.6f,3,true,0,true};
            ridebook::PositionDensity expected;
            for(int mode=0;mode<4;++mode){
                if(mode){
                    j.reset();j.manual=true;
                    atlas.beginFrame();j.passage.prepare(atlas.rideFiles(),lookup,t,true);end();starts=mounts;
                    auto& b=j.passage.active();b.anchor=measured;b.trip.started=true;
                    if(mode==2)j.passage.observe(late);
                    ridebook::RadioNoise tune;tune.power=mode==1?0:1;
                    assert(j.radio.sample(when,0,1,0,0,0,0,0,tune));
                    j.condition(when);
                    auto state=b.trip.joint.find(b.trip.selected);
                    assert(state && state->reports==1);
                    if(mode==1)assert(!state->constrained);
                }
                if(mode!=2)j.passage.observe(late);
                assert(j.passage.active().anchor.at==tick);
                assert(binding::cardPosition(marker,law,when));
                if(!(mode%2))expected=law;
                assert(law.n && law.n==expected.n && law.total==expected.total);
                for(unsigned k=0;k<law.n;++k){
                    auto &a=law.paths[k],&b=expected.paths[k];assert(a.mass==b.mass);
                    for(int i=0;i<=law.N;++i)assert(a.x[i]==b.x[i] && a.law.at(i)==b.law.at(i));
                }
            }
            // Compare a block that crosses the receiver fix with half
            // power on the part after it. The previous block stays on SD.
            float gain=0;
            for(bool split:{false,true}){
                j.reset();j.manual=true;
                atlas.beginFrame();j.passage.prepare(atlas.rideFiles(),lookup,t,true);end();starts=mounts;
                auto& b=j.passage.active();b.anchor=measured;b.trip.started=true;
                auto at=measured.at;
                if(split){
                    phone::RollingBatch batch;batch.count=2;batch.phoneEnd=5000;batch.end=at+1500;
                    batch.scores[0]=-127;batch.scores[1]=127;
                    assert(j.roll(batch,nullptr)==2 && !j.roll(batch,nullptr));
                }else assert(CardTurn{}.rolling(j.passage,{at,at+1500},.5f)==CardTurn::Applied);
                auto state=b.trip.joint.find(b.trip.selected);
                assert(state && b.anchor.at==at && !j.visits());
                if(!split)gain=state->logGain();
                assert(gain && gain==state->logGain());
            }
            // An SD session owns both receivers. A radio gap preserves
            // the learned rates. The next train gets two fresh priors.
            assert(j.radio.sample(when+5000,0,1,7,1,1,0,0,{},1));
            assert(j.phoneRadio.sample(when+5000,0,1,7,6,6,0,0,{},1));
            j.gap();
            assert(j.radio.surface().signals==1 && j.phoneRadio.surface().signals==6);
            assert(j.select(CardJourney::ChangeRow,when+10000));
            assert(!j.radio.surface().looks && !j.phoneRadio.surface().looks);
            j.reset();assert(!binding::cardEndurance(s,policy,when));
        }
        float last=entry*.01f;int age=0;uint32_t atExit=0;
        for(age=4;age<2000;++age){
            MapEstimate marker;
            assert(passage.position(marker,law,5000+1000*age));
            auto at=marker.train.point.chain;
            assert(at>last && marker.pose.v>0 && marker.visible() && law.n);
            assert(field::norm(marker.axes.at(0,law.paths[0].chain).p-marker.pose.p)<.1f);
            if(!atExit && at>=bore.hi)atExit=5000+1000*age;
            last=at;
            if(at>=exit*.01f)break;
        }
        assert(age>600 && age<2000 && mounts==starts);
        printf("Channel: %.1f km, %d s simulated gap, zero SD starts\n",(exit-entry)*.00001,age);
        if(pc.annotated()){
            // Replay the forecast at its median exit. An actual all-dark
            // report should shift mass back into the tunnel exactly once.
            MapEstimate marker;assert(atExit && passage.position(marker,law,atExit));
            auto prob=[&]{return law.probability(bore.lo,bore.hi);};
            float before=prob(),chain=marker.train.point.chain;
            float open=passage.openTrack(atExit,{});
            assert(open>.15f && open<.7f && open+before<1.05f);
            ridebook::RailRadio rf;assert(rf.sample(atExit,0,1,0,0,0,0,0,{},open));
            float looks=rf.surface().looks;
            assert(fabsf(looks-open*open)<1e-5f);
            passage.condition(rf,atExit);
            assert(passage.position(marker,law,atExit) && marker.train.reports==1);
            float after=prob();
            printf("Channel: %.1f km bore, dark report P(inside) %.4f -> %.4f, median shift %.0f m\n",
                   (bore.hi-bore.lo)*.001,before,after,marker.train.point.chain-chain);
            assert(before>.3f && before<.7f && after>before+.1f && marker.train.point.chain<chain);
            passage.condition(rf,atExit);
            assert(passage.position(marker,law,atExit) && marker.train.reports==1 && prob()==after && mounts==starts);
            assert(rf.surface().looks==looks && passage.openTrack(atExit,{})<open);
            // Deliver the same fix in measurement order and 388 seconds
            // late, across a checkpoint rotation. Freeze each report's
            // contrast, as on a Bluetooth retry. Compare every motion cell.
            auto tick=atExit-58000;
            auto p=passage.forecast(tick);
            sd::CurvePosition point;
            assert(p.ok && pc.position(offline,leg,uint32_t(p.chain*100),point)==sd::PathStatus::Ok);
            auto seed=branch.anchor;
            sd::ReceiverEpoch cached{int32_t(lround(point.latE6*.1)),int32_t(lround(point.lonE6*.1)),
                seed.fix.utc+(tick-seed.at)/1000,tick,p.speed*3.6f,3,true,0,true};
            // A cached provider observation predates train selection.
            // Reweight only once per geometry, and once again on a rebuild.
            {
                auto& j=*binding::cardRide;j.reset();
                ProviderLocation net{cached.stamp(),tick,999,cached.lat*100,cached.lon*100,300,true};
                // The phone saw just two satellites before the service
                // became available. A replay split after one channel must
                // wait for its partner and later score each geometry once.
                ridebook::pixel::RangeObservation pair[2];
                phone::PhoneFusion link;pointSignals(link,passage,0,p.chain+500,pair);
                phone::RangePiece part;part.utcMs=net.utcMs;part.at=tick;part.count=2;part.channel=pair[0];
                assert(!j.ranges.take(part) && !j.useRange());
                part.index=1;part.channel=pair[1];assert(j.ranges.take(part) && !j.useRange());
                assert(!j.ranges.keep(part.utcMs,tick,UINT32_MAX,pair,2));
                {
                    static Network rails;rails.reset();
                    assert(!j.ranges.graph(rails)); // waiting for an anchor
                    auto pos=RailChart::point(cached.lon,cached.lat);
                    rails.observe({tick*.001f,pos,{},300,true,0});
                    atlas.beginFrame();assert(rails.refresh(tick,atlas.trackFile()));end();
                    assert(j.ranges.graphPending(rails) && j.ranges.graph(rails));
                    assert(!j.ranges.graph(rails) && rails.codes.used==part.utcMs);
                    // Rebuild in timestamp order when an older pair arrives.
                    assert(j.ranges.keep(part.utcMs-1000,tick-1000,UINT32_MAX,pair,2));
                    assert(j.ranges.graph(rails) && rails.codes.used==part.utcMs-1000);
                    assert(j.ranges.graph(rails) && rails.codes.used==part.utcMs);
                    j.ranges.solution(part.utcMs-1000);
                    assert(j.ranges.graph(rails) && rails.codes.used==part.utcMs);
                    assert(!j.ranges.graphPending(rails));
                    assert(j.ranges.graphEpochs==2 && j.ranges.graphPasses==4);
                    rails.departureNoise(ridebook::departureTrial());
                    assert(j.ranges.graphPending(rails) && j.ranges.graph(rails));
                    rails.departureNoise(ridebook::departureTrial());
                    assert(!j.ranges.graphPending(rails) && j.ranges.graphEpochs==2);
                    // Changing only the running clock must replay open
                    // codes once. Repainting keeps this same posterior.
                    rails.searchMotion(true);
                    assert(j.ranges.graphPending(rails) && j.ranges.graph(rails));
                    rails.searchMotion(true);
                    assert(!j.ranges.graphPending(rails) && j.ranges.graphEpochs==2);
                    // The next anchor closes the live group once. Every
                    // later receiver update transports its posterior.
                    rails.observe({tick*.001f+1,pos,{},15,true,0});
                    assert(j.ranges.graph(rails) && rails.closed.used==part.utcMs);
                    unsigned passes=j.ranges.graphPasses;
                    for(int t=2;t<=100;++t){
                        rails.observe({tick*.001f+t,pos,{},15,true,0});
                        assert(!j.ranges.graphPending(rails));
                    }
                    assert(j.ranges.graphPasses==passes && j.ranges.graphEpochs==2);
                    // An out-of-order anchor invalidates the compressed
                    // prefix. A shared solution removes its vote.
                    rails.observe({tick*.001f+80.5f,pos,{},10,true,0},true);
                    assert(j.ranges.graphPending(rails) && j.ranges.graph(rails));
                    assert(!j.ranges.graphPending(rails) && rails.closed.used==part.utcMs);
                    j.ranges.solution(part.utcMs);
                    assert(!j.ranges.graphPending(rails) && !rails.closed.used);
                    // Keep the original raw group for the timed-route test.
                    j.ranges.clear();
                    assert(j.ranges.keep(part.utcMs,tick,UINT32_MAX,pair,2));
                }
                auto sample=j.providers.add(net);assert(sample && sample->power>0 && sample->power<1);
                assert(!j.providers.add(net));
                for(int rebuild=0;rebuild<2;++rebuild){
                    j.passage.clear();atlas.beginFrame();j.passage.prepare(atlas.rideFiles(),lookup,t,true);end();
                    auto& b=j.passage.active();
                    j.providers.condition(j.passage);assert(!b.anchor.fix.utc);
                    b.anchor=seed;b.trip.started=true;
                    assert(j.passage.position(marker,law,tick));float prior=marker.train.positionSpread;
                    j.providers.condition(j.passage);
                    auto revision=j.passage.revision();
                    assert(j.passage.position(marker,law,tick) && marker.train.positionSpread<prior);
                    assert(b.anchor.at==seed.at && !j.visits());
                    j.providers.condition(j.passage);assert(j.passage.revision()==revision);
                    auto chain=marker.train.point.chain;
                    assert(j.useRange() && !j.useRange() && b.anchor.at==seed.at);
                    assert(j.passage.position(marker,law,tick) && marker.train.point.chain!=chain);
                    auto after=j.passage.revision();
                    assert(!j.ranges.keep(part.utcMs,tick,UINT32_MAX,pair,2) && j.passage.revision()==after);
                }
                assert(j.ranges.keep(part.utcMs+1000,tick+1000,UINT32_MAX,pair,2));
                j.ranges.solution(part.utcMs+1000);
                assert(!j.useRange());
                net.sample++;net.utcMs+=1000;
                auto correlated=j.providers.add(net);
                assert(correlated && correlated->power>0 && correlated->power<sample->power*.01f);
                // An unmatched rider can use code differences before
                // boarding. Reloading the timetable must not move this
                // branch by applying those same numbers twice.
                j.reset();
                RideReading seedArea{};seedArea.raw=RailChart::point(cached.lon,cached.lat);
                seedArea.tick=tick;seedArea.sigma=350;seedArea.kmh=NAN;
                j.connection.observe(seedArea,true);
                assert(j.ranges.keep(part.utcMs,tick,UINT32_MAX,pair,2));
                assert(j.useRange() && !j.useRange());
                auto afterArea=j.connection.centre;
                assert(field::norm(afterArea-seedArea.raw)>1 && !j.connection.haveReading);
                j.passage.clear();assert(!j.useRange() && field::norm(afterArea-j.connection.centre)==0);
                j.reset();
                // Between trains we have a horizontal prior from a network
                // report. The same two codes supply a difference, never a
                // GPS position or a fabricated boarding event.
                j.changeMode(tick-5000);
                assert(j.ranges.keep(part.utcMs,tick,UINT32_MAX,pair,2));
                assert(!j.useRange()); // still waiting for the plane prior
                RideReading r{};r.raw=RailChart::point(cached.lon,cached.lat);
                r.tick=tick;r.sigma=350;r.kmh=NAN;
                j.connection.observe(r,true);
                assert(j.useRange() && !j.useRange() && !j.connection.haveReading);
                assert(j.connection.variance>=r.sigma*r.sigma && field::norm(j.connection.centre-r.raw)>1);
                assert(!j.passage.ready() && !j.visits());
                j.changeMode(tick+1000);assert(!j.useRange());
            }
            ridebook::PositionDensity expected;
            // 4: a neutral turn in the late reply. 5 and 6: an informative
            // turn with the GPS fix, on time and late respectively.
            for(int mode=0;mode<7;++mode){
                auto& j=*binding::cardRide;j.reset();j.manual=true;
                atlas.beginFrame();j.passage.prepare(atlas.rideFiles(),lookup,t,true);end();starts=mounts;
                auto& b=j.passage.active();b.anchor=seed;b.trip.started=true;
                auto deliver=[&]{
                    if(mode>=4){
                        CardTurn turns;
                        if(mode==4)turns.model.coupled=0;
                        assert(turns.observe(j.passage,{tick-3000,tick,3,.2f,.15f,.04f})==CardTurn::Applied);
                    }
                    j.passage.observe(cached);
                };
                bool onTime=mode==0 || mode==5;
                for(int i=0;i<198;++i){
                    unsigned at=atExit+(i-131)*5000;
                    if(onTime && i==120)deliver();
                    assert(j.radio.sample(at,0,1,7,0,0,0,0,{},.1f));
                    j.condition(at);
                    if(mode==3 && i==151){
                        // Surveyed terrain survives a new motion grid.
                        // The stored likelihood needs zero further reads.
                        ridebook::RailView panels[2];auto& v=panels[0];bool use[]={true,false};
                        assert(b.query(at).valid() && v.freeze(b.fusion,b.tt,b.trip,b.anchor,at,j.radio,
                                                              b.profile.portals(),true));
                        for(unsigned u=0;u<v.count;++u)v.vote[u]=v.chain[u]<bore.hi+4000?.8f:-.8f;
                        assert(j.passage.conditionViews(j.radio,at,at,panels,use));
                    }
                }
                auto last=atExit+330000;
                float learned=j.radio.surface().looks;
                // An intervening phone panel cannot be reconstructed
                // from counts. Keep all evidence on the original cells.
                if(mode==2){
                    phone::PhoneFusion other;phone::Sky sky;sky.at=last;
                    assert(other.survey(j.passage,sky,j.phoneRadio));
                }
                if(mode==4){
                    // An uninformative late block must preserve the radio
                    // history BEFORE it. The next GPS fix needs that history.
                    auto revision=b.trip.revision;
                    CardTurn quiet;
                    assert(quiet.motion(j.passage,{tick+17000,tick+20000},0,false)==CardTurn::Applied);
                    assert(b.trip.revision==revision);
                }
                if(!onTime)deliver();
                auto state=b.trip.joint.find(b.trip.selected);
                assert(state && state->lastRf==last && j.radio.surface().looks==learned);
                if(mode==2){assert(state->reports==198 && b.anchor.at==seed.at);continue;}
                assert(b.anchor.at==tick && state->reports==78);
                auto gain=state->logGain();
                j.passage.observe(cached);j.condition(last);
                assert(state->reports==78 && state->logGain()==gain);
                assert(j.passage.position(marker,law,last) && mounts==starts);
                if(mode==3){
                    assert(state->views==1 && b.trip.joint.views.panels==1);
                    assert(fabsf(law.median()-expected.median())>.01f);continue;
                }
                if(onTime)expected=law;
                assert(law.n && law.n==expected.n && law.total==expected.total);
                for(unsigned k=0;k<law.n;++k){
                    auto &a=law.paths[k],&b=expected.paths[k];assert(a.mass==b.mass);
                    for(int i=0;i<=law.N;++i)assert(a.x[i]==b.x[i] && a.law.at(i)==b.law.at(i));
                }
            }
            binding::cardRide->reset();
            // The next fix predates both checkpoints. Preserve every
            // likelihood even when the exact chronology no longer fits.
            for(unsigned i=1;i<=200;++i){
                auto now=atExit+5000*i;
                assert(rf.sample(now,0,1,0,0,0,0));passage.condition(rf,now);
            }
            auto now=atExit+1000000;
            auto origin=branch.anchor.at;
            auto measured=origin+80000;
            auto pos=passage.forecast(measured);
            sd::CurvePosition xy;
            assert(pos.ok && pc.position(offline,leg,uint32_t(pos.chain*100),xy)==sd::PathStatus::Ok);
            sd::ReceiverEpoch late{int32_t(lround(xy.latE6*.1)),int32_t(lround(xy.lonE6*.1)),
                branch.anchor.fix.utc+80,measured,pos.speed*3.6f,3,true,0,true};
            auto key=branch.trip.selected;
            auto evidence=branch.trip.joint.find(key)->logGain();
            passage.observe(late);
            auto state=branch.trip.joint.find(key);
            assert(state && state->reports==201 && state->logGain()!=evidence && branch.anchor.at==origin);
            assert(branch.trip.joint.at==now && state->lastRf==now);
            auto revised=state->logGain();
            passage.observe(late);passage.condition(rf,now);
            assert(state->reports==201 && state->logGain()==revised && mounts==starts);
        }
    }
    printf("Inferred: %s %s -> %s, %.1f km, %zu corridor checks, +5 min, zero further reads\n",
           t.label,t.here.name,t.next.name,len*.00001,via.size());
}
// Test both timetable curves against a third railway on the local map.
static void diversion(const CardTrain& service){
    if(feed.parisMinute!=december.parisMinute)return;
    auto& j=*binding::cardRide;
    j.reset();j.bind(atlas.timetableId());j.manual=true;j.choice=service;
    j.page.trains[0]=service;j.page.total=j.page.n=1;j.page.status=sd::Status::Ok;
    auto& path=j.passage;
    atlas.beginFrame();path.prepare(atlas.rideFiles(),lookup,service,true);end();
    binding::cardNet.reset();binding::sdOnly=true;
    auto fix=[&](int hour,int minute,field::V p,float bearing,float v,bool detour){
        auto when=stamp(hour,minute,16);
        uint32_t now=1000*(when-service.departure);
        float angle=bearing*.017453293f;
        RideReading r{uint32_t(1000*(when%86400)),now,uint32_t(when),-1,v,10,p,{},false,{sinf(angle),cosf(angle)}};
        r.latE5=lround(RailChart::latitude(p)*100000);r.lonE5=lround(RailChart::longitude(p)*100000);
        r.fromPhone=true;binding::receiverCentre=p;
        binding::cardObserve(r,false);binding::cardWork(now);
        assert(path.diverted()==detour && j.manual && j.page.total==1 && ridebook::sameRun(j.pinned(),service.key()));
        MapEstimate e;ridebook::PositionDensity law;
        assert(binding::cardPosition(e,law,now) && e.visible() && e.axes.local(0)==detour);
        assert(field::norm(e.pose.p-p)<100 && e.train.point.ok!=detour);
        assert(!j.stops.n && !j.visits());
        checkSnapshot(path,e);
        if(!detour)return;
        auto reads=mounts;float w=path.localProbability(),kept=0;
        assert(w>.99f && law.n>path.branches() && law.n<=field::BeamSize);
        for(unsigned k=0;k<law.n;++k){
            assert(ridebook::sameRun(law.paths[k].key,service.key()));
            if(e.axes.local(k))kept+=law.paths[k].mass;
        }
        assert(fabsf(kept-w)<.00001f);
        assert(field::norm(e.axes.at(0,e.axes.graphCentre).p-e.pose.p)<.1f);
        std::vector<uint8_t> base(field::Plane),fb(field::Plane);
        auto camera=followPage(e.pose,e.pose.p,false,nullptr);
        auto wrong=[](float){assert(false);return field::Pose{};};
        assert(drawRibbon(fb.data(),base.data(),camera,{},false,MapRows,law,0,wrong,&e.axes)>0);
        field::Pose ahead;
        if(binding::cardAhead(ahead,now))assert(field::norm(ahead.p-p)<2000);
        MapEstimate later;
        assert(binding::cardPosition(later,law,now+300000) && later.axes.local(0));
        assert(path.localProbability()==w && mounts==reads);
    };
    fix(0,45,{-313730,-146110},4,65,false);
    fix(0,55,{-296180,-139060},90,115,true);
    fix(2,50,{-300850,22540},12,55,false);
    j.reset();binding::cardNet.reset();
    binding::sdOnly=binding::awayFromTable=binding::awayFromGraph=false;
    assert(!path.localProbability());
}
// Test real service dates and endpoints, including observations after midnight on the previous service day.
// The simulated receiver supplies UTC, never station-local timestamps.
static void international(){
    using E=sd::Event;
    auto find=[&](std::initializer_list<sd::Observation> obs,const char* name,int minutes=0){
        sd::StationRide ride;TrainPage page;CardTrain pick;
        assert(ride.restore(obs.begin(),obs.size()));atlas.beginFrame();assert(lookup.begin(atlas.rideFiles()));
        sd::Match last{};
        for(unsigned skip=0;;skip+=page.n){
            assert(lookup.find(ride,page,pick,false,0,skip?&last:nullptr));
            assert(page.table==0 && page.n && page.skipped==skip);
            for(unsigned k=0;k<page.n;++k){
                auto t=page.trains[k];
                if(strcmp(t.label,name) || t.minutes()!=minutes)continue;
                printf("Dated: %s %s -> %s (%+d min), rank %u/%u\n",name,t.here.name,t.next.name,minutes,skip+k+1,page.total);
                end();return t;
            }
            assert(page.more());last=page.trains[page.n-1].match;
        }
    };
    sd::Observation nice{4370456,726190,stamp(18,0,15),E::Departure};
    sd::Observation marseille{4329620,540659,stamp(20,32,15),E::Departure};
    sd::Observation paris{4884228,236489,stamp(5,55,16),E::Arrival};
    auto sleeper=find({nice,marseille},"5772");
    assert(sleeper.next.utc==paris.utc && !strcmp(sleeper.next.name,"Paris Austerlitz"));
    inferredPassage(sleeper,730,970,{{44043690,4894080}});
    diversion(sleeper);
    auto arrived=find({nice,marseille,paris},"5772");
    assert(!arrived.next.utc && sd::same(arrived.match.at.key,sleeper.match.at.key));
    auto nord=stamp(8,feed.parisMinute,16),london=stamp(10,30,16);
    sd::Observation start{4888095,235531,nord,E::Departure},finish{5153142,-12613,london,E::Arrival};
    auto train=find({start},"9015");
    assert(train.next.utc==london && train.next.utc-train.departure==(150-feed.parisMinute)*60);
    inferredPassage(train,470,510,{{49450070,2697390},{50561680,3126330},{50894640,1816160},{51092210,1116430},{51397500,440360}});
    assert(sd::same(train.match.at.key,find({start,finish},"9015").match.at.key));
    for(auto lag:{20,60}){
        auto late=start;late.utc+=60*lag;
        assert(sd::same(train.match.at.key,find({late},"9015",lag).match.at.key));
    }
    // A spurious station observation in the middle must not poison a pinned run.
    sd::Observation calls[]={start,{5150209,-11383,london-600,E::Present},finish};
    sd::StationRide ride;TrainPage page;auto pin=train;
    atlas.beginFrame();assert(lookup.begin(atlas.rideFiles()));
    assert(ride.restore(calls,2) && lookup.find(ride,page,pin,true,0));
    assert(page.total==1 && page.status==sd::Status::NoStation && pin.match.at.seq==0);
    assert(ride.restore(calls,3) && lookup.find(ride,page,pin,true,0));
    assert(page.status==sd::Status::Ok && pin.match.at.seq==1 && !pin.next.utc);
    assert(ride.restore(&start,1) && lookup.find(ride,page,pin,true,0));
    assert(pin.match.at.seq==1 && sd::same(train.match.at.key,pin.match.at.key));end();

    // Start the reader early on the platform. Keep a single dwell, then choose the train during a gap.
    journey.reset();
    for(unsigned s=0;s<=360;++s){
        journey.add({start.lat,start.lon,nord-360+s,s*1000,0,8});
        if(s==8){
            fakeMsStep=8;atlas.beginFrame();atlas.service=[](){return false;};
            assert(!journey.tick(s*1000,atlas.rideFiles()) && atlas.rideFiles().interrupted());
            fakeMsStep=0;end();
            assert(!journey.error && journey.hasWork() && !journey.visits() && !atlas.service);
        }
        atlas.beginFrame();bool changed=journey.tick(s*1000,atlas.rideFiles(),s>=120 && s<130);end();
        assert(changed==(s==8 || s==130 || s==250) && !journey.error);
    }
    assert(journey.visits()==1 && journey.stops.n==1 && journey.stops.visits[0].observed_ms()==360000);
    journey.gap();unsigned i=0;
    for(;;){
        while(i<journey.page.n && strcmp(journey.page.trains[i].label,"9015"))++i;
        if(i<journey.page.n || !journey.page.more())break;
        assert(!journey.select(journey.page.n+2,360000));
        atlas.beginFrame();assert(journey.tick(360000,atlas.rideFiles(),true));end();
        assert(!journey.error);i=0;
    }
    assert(i<journey.page.n && journey.select(i+2,360000) && journey.manual && journey.page.total==1);
    auto before=mounts;char line[66];const char* title;
    auto t=journey.route(journey.pinned(),title,zones);journey.footer(line,zones,360000);
    assert(!strcmp(title,"9015") && !t.from.utc && !t.to.utc);
    assert(t.from.seconds==9*3600+60u*feed.parisMinute && t.to.seconds==10*3600+1800);
    assert(strstr(line,"9015") && strstr(line,"St-Pancras-International") && strstr(line,"10:30"));
    assert(!strstr(line,"min") && journey.list.items[0].minutes==INT16_MIN);
    printf("Picker %s -> 10:30 (%d min); footer: %s\n",feed.parisClock,int((london-nord)/60),line);
    assert(mounts==before && strlen(line)<=63);
    atlas.beginFrame();journey.tick(361000,atlas.rideFiles());end();
    before=mounts;auto replayed=journey.passage.forecast(361000);
    assert(replayed.ok && journey.passage.active().anchor.at==360000);
    assert(journey.passage.forecast(960000).chain>replayed.chain && mounts==before);
    assert(journey.stops.n==1 && journey.stops.visits[0].observed_ms()==360000);
    journey.reset();

    GpsClock clock;ZoneLatch zone;char display[6];int64_t rtc=0;unsigned resets=0;
    auto fix=[&](int lat,int lon,int64_t utc){
        assert(clock.observe(utc,0,1100,1100,[&](){return rtc;},[&](int64_t us){rtc=us;++resets;return true;}));
        return zone.fix(zones.locate(lat*.00001,lon*.00001),utc);
    };
    auto local=[&](const char* expected){
        clock.format(display,rtc/1000000,zones.offset(zone.id,rtc/1000000));
        assert(!strcmp(display,expected));
    };
    assert(fix(start.lat,start.lon,nord));local(feed.parisClock);int fr=zone.id;
    rtc+=(london-nord-1)*1000000;local("11:29");
    assert(!fix(finish.lat,finish.lon,london-1) && !fix(finish.lat,finish.lon,london-1));
    rtc+=1000000;assert(fix(finish.lat,finish.lon,london));local("10:30");
    assert(resets==1 && rtc==london*1000000);
    auto july=stamp(12,0,1,7,2027);assert(zones.offset(fr,july)==120 && zones.offset(zone.id,july)==60);

    auto tl=find({{5153312,-12762,stamp(10,42,16),E::Departure}},feed.tl);
    inferredPassage(tl,2,3,{{51530470,-119680}});
    assert(!strcmp(tl.next.name,"Farringdon") && tl.next.utc==stamp(10,46,16));
    assert(sd::same(tl.match.at.key,find({{5153312,-12762,stamp(10,42,16),E::Departure},
        {5152004,-10385,stamp(10,46,16),E::Arrival}},feed.tl).match.at.key));
    sd::Observation waterloo{5150209,-11383,stamp(11,0,16),E::Departure};
    auto sw=find({waterloo},feed.sw);
    inferredPassage(sw,37,43,{{51470060,-157980},{51381200,-337850}});
    assert(sw.next.utc==stamp(11,24,16) && !strcmp(sw.next.name,"Woking"));
    auto south=find({waterloo,{5123733,-58123,stamp(11,32,16),E::Arrival},
        {5085448,-98206,stamp(12,28,16),E::Departure},{5079823,-108965,stamp(12,43,16),E::Arrival}},feed.sw);
    assert(sd::same(sw.match.at.key,south.match.at.key) && !strcmp(south.here.name,"Portsmouth & Southsea"));
    assert(south.next.utc==stamp(12,48,16) && !strcmp(south.next.name,"Portsmouth Harbour"));
}
// Simulate a single synchronous measurement, including an unknown common
// receiver clock, on the real baked geometry. The phone gives no position.
static void pointSignals(phone::PhoneFusion& link,CardPassage& path,unsigned k,float chain,ridebook::pixel::RangeObservation* pair){
    using namespace ridebook::pixel;
    Orbits nav;Epoch e;
    constexpr int week=2300,tow=32000;
    e.utcMs=EpochMs+(week*604800LL+tow-18)*1000;
    auto p=path.trace({int(k),1,0},chain).p;float h=path.height(k,chain);
    XYZ truth=ecef(RailChart::latitude(p),RailChart::longitude(p),std::isfinite(h)?h+link.geoidM:link.unknownM);
    for(unsigned i=0;i<4;++i){
        auto& o=nav.channels[i].active;
        o.week=week%1024;o.toc=o.toe=tow;o.root=5154;o.node=i*.9;o.tilt=.94;o.m0=.7*i;
        double tx=tow-.075,clock;
        for(int j=0;j<4;++j){
            auto sv=o.transmit(tx,clock);
            tx=tow-(geometric(truth,sv)-clock)/C;
        }
        e.rows[e.n++]={llround(tx*1e9),12000,8,35,0,0,i+1};
    }
    if(pair)e.n=2;
    assert(link.panel.prepare(e,nav,[&](unsigned i,const RangeObservation& row){if(pair)pair[i]=row;}));
}
static void railContext(CardPassage& path,const CardTrain& service,uint32_t t){
    auto files=atlas.rideFiles();
    if(!files.refs->context[service.source].bytes)return;
    auto& b=path.active();auto plan=b.plan();auto& map=b.profile.portals();
    for(unsigned i=0;i<path.branches();++i)assert(path.branch(i).context.ready());
    unsigned known=0,all=0,groups=0,maximum=0,tunnels=0;
    for(float s=0;s<plan.stop(plan.n-1).chain;s+=128){
        auto z=path.height(s);
        if(std::isfinite(z)){++known;assert(z>=-500 && z<7000);}
        ++all;
    }
    for(unsigned j=0;j<map.count(0);++j)tunnels+=map.span(0,j).kind==ridebook::RailPortals::Bore;
    for(unsigned i=0;i<plan.n;++i){
        auto a=plan.stop(i);auto tracks=b.tt.tracks.at(a.chain);
        if(!tracks.count())continue;
        ++groups;maximum=std::max(maximum,tracks.count());
        assert(tracks.chain()==a.chain && tracks.count()>=2);
        ridebook::TrackLaw law(tracks,{});
        assert(fabsf(tracks.count()*law.probability(0)-1)<1e-5);
        auto p=tracks.point(0);
        ridebook::TrackLaw fix(tracks,{p.east,p.north,a.chain,9});
        assert(fix.probability(0)>fix.probability(tracks.count()-1));
    }
    auto load=b.context.traffic();
    printf("Context %s: %u/%u heights, %u tunnels, %u platform groups (max %u), meets=%d, publisher=%d\n",
           service.label,known,all,tunnels,groups,maximum,!!load,!path.inferred());
    assert(known && map.count(0) && b.fusion.tuning().meets==load && b.fusion.tuning().dwell.enabled());
    assert(std::isnan(path.height(-1)) && std::isnan(path.height(plan.stop(plan.n-1).chain+10)));
    if(strcmp(service.label,"LIX 2930"))return;
    assert(tunnels && groups && load && files.refs->sky.bytes);
    auto h=b.trip.hint;
    // Probe a recorded sky with a deliberately late read, cancellation,
    // a successful update and the same panel a second time.
    CardSkyline sky;FlashSkyline scan;scan.reset();
    for(int k=0;k<8;++k)scan.add(k*45,5+k,32);
    bool used=false;
    for(unsigned sec=260;sec<3000 && !used;sec+=75){
        uint32_t now=t+sec*1000;ridebook::RailRadio rf;
        assert(rf.sample(now,0,2,12,8,7,0));path.condition(rf,now);
        auto before=b.query(now);assert(before.valid());
        auto revision=b.trip.revision;auto bytes=atlas.readBytes;
        auto at=[&](){return now;};auto go=[](){return false;};
        atlas.beginFrame();
        assert(!sky.condition(path,rf,scan,now,files,at,[](){return true;}));
        assert(!sky.condition(path,rf,scan,now,files,[&](){return now+4501;},go));
        assert(revision==b.trip.revision);
        used=sky.condition(path,rf,scan,now,files,at,go);
        end();
        if(!used)continue;
        auto contrast=sky.contrasts;
        auto after=b.query(now);assert(after.valid() && b.trip.revision>revision && after.estimate.views);
        printf("Sky: %u/%u sites, %u directional contrasts; median %.1f -> %.1f m, %u bytes\n",
               sky.found,sky.sites,contrast,before.estimate.point.chain,after.estimate.point.chain,atlas.readBytes-bytes);
        unsigned m=mounts;revision=b.trip.revision;atlas.beginFrame();
        assert(!sky.condition(path,rf,scan,now,files,at,go));end();
        assert(mounts==m && b.trip.revision==revision);
    }
    assert(used);
    // Compare the earlier crossing-only trial. The RF and map queries
    // must use the same leg table. A read failure must leave it detached.
    CardPassage trial;atlas.beginBoard();trial.prepare(files,lookup,service,true,false,true);end();
    auto& a=trial.active();
    assert(trial.ready() && a.fusion.tuning().meets==a.context.traffic() && a.context.traffic());
    assert(!a.fusion.tuning().dwell.enabled());
    h.delay=ridebook::DelayBand::choose(2);
    assert(path.seed(h) && trial.seed(h));
    float diff=0;unsigned m=mounts;
    for(unsigned j=1000;j<6500;j+=90){
        uint32_t now=t+j*1000;
        auto left=b.query(now),right=a.query(now);assert(left.valid() && right.valid());
        diff=std::max(diff,fabsf(left.estimate.positionSpread-right.estimate.positionSpread));
    }
    assert(diff>0 && m==mounts);
    printf("Traffic control: %.1f m max change to spread\n",diff);
    phone::PhoneFusion link;
    uint32_t when=t+1400000;
    auto before=b.query(when);assert(before.valid());
    float centre=before.estimate.point.chain;
    auto& cells=before.density->paths[0];
    float target=cells.x[16];
    pointSignals(link,path,0,target);
    assert(link.ranges(path,when,-1));
    float after=b.query(when).estimate.point.chain;
    printf("Phone codes: %.1f -> %.1f m towards %.1f m on the schedule cells\n",centre,after,target);
    assert(fabsf(after-target)<fabsf(centre-target) && !b.anchor.fix.utc);
    auto revision=b.trip.revision;
    phone::Sky empty;empty.at=when+4000;
    ridebook::RailRadio receiver;
    assert(link.survey(path,empty,receiver) && !link.survey(path,empty,receiver) && b.trip.revision==revision+1);
    // A real resident path, a synthetic turn and the same timetable cells.
    // No receiver fix or new SD access, including for a repeated window.
    CardTurn turns;
    ridebook::TurnObservation turn{when+4000,when+7000,0,.2f,.15f,.04f};
    float peaks[2]={},longest=b.tt.anchors[b.tt.stations-1].chain;
    for(float s=30;s+90<longest;s+=30){
        float bend=turns.model.predict(s,s+60,CardTurn::Chord{path,0});
        if(std::isfinite(bend))peaks[bend>0]=std::max(peaks[bend>0],fabsf(bend));
    }
    assert(peaks[0]>2 && peaks[1]>2);
    auto prior=b.query(turn.end);assert(prior.valid());
    float beforeSpread=prior.estimate.positionSpread;
    CardTurn neutral;neutral.model.coupled=0;
    auto clock=b.trip.joint.at;
    assert(neutral.observe(path,turn)==CardTurn::Applied);
    assert(b.trip.joint.at==clock && b.trip.revision==revision+1);
    assert(turns.observe(path,turn)==CardTurn::Applied);
    assert(turns.observe(path,turn)==CardTurn::Overlap && b.trip.revision==revision+2);
    auto posterior=b.query(turn.end);assert(posterior.valid());
    assert(fabsf(posterior.estimate.positionSpread-beforeSpread)>.001f);
    printf("Curvature: both turn signs; synthetic straight changed spread %.2f -> %.2f m with zero SD mounts\n",
           beforeSpread,posterior.estimate.positionSpread);
    auto next=turn;next.start=turn.end;next.end+=3000;
    assert(turns.motion(path,next,NAN,true)==CardTurn::Invalid);
    assert(turns.motion(path,next,1.01f,false)==CardTurn::Invalid);
    auto mark=b.trip.revision;
    assert(turns.motion(path,next,-.4f,true)==CardTurn::Applied);
    assert(turns.motion(path,next,-.4f,false)==CardTurn::Overlap);
    assert(b.trip.revision==mark+1 && b.trip.joint.at==next.end);
    assert(mounts==m && !b.anchor.fix.utc);
}
#ifdef H752_SD_FAST
static void packedBoards(BoardDirectory& dir){
    using R=ridebook::Relation;
    for(const char* from:{"london waterloo","paris nord","luzern"}){
        uint16_t ids[325];assert(dir.search(from,false,ids));
        unsigned id=ids[0],departures=0,cold=0;
        std::string expected;
        for(auto mode:{Sidecar::Missing,Sidecar::IndexFault,Sidecar::BlockFault,Sidecar::Good}){
            sidecar=mode;atlas.invalidate();
            std::fill_n(sidecarReads,9,0);sidecarIndex=sidecarShuffle=0;
            for(unsigned pass=0;pass<2;++pass){
                unsigned bytes=atlas.readBytes;
                atlas.beginBoard();assert(dir.scan(lookup,atlas.rideFiles(),id,1797418680,R::Here,0));end();
                bytes=atlas.readBytes-bytes;
                auto dest=!strcmp(from,"london waterloo")?"portsmouth":!strcmp(from,"paris nord")?"pancras":"brienz";
                if(dir.search(dest,true,ids))dir.filter(ids[0],zones);
                else dir.filter(BoardDirectory::None,zones);
                std::string rows;
                for(unsigned j=0;j<dir.n;++j){
                    auto& r=dir.rows[j];
                    rows+=std::string(r.train)+":"+std::to_string(r.dep)+":"+std::to_string(r.arr)+";";
                }
                if(mode==Sidecar::Missing && !pass){
                    departures=dir.departures();expected=rows;cold=bytes;
                    assert(departures && !rows.empty());
                }
                assert(dir.departures()==departures && rows==expected);
                if(pass && cold<544*4096)assert(!bytes);
                if(mode==Sidecar::Good && !pass){
                    printf("PACK %s departures=%u options=%u raw=%u packed=%u index=%u shuffled=%u sectors=",
                           from,departures,dir.n,cold,bytes,sidecarIndex,sidecarShuffle);
                    for(unsigned i=1;i<=6;++i)printf(" %u",sidecarReads[i]);
                    puts("");
                    assert(sidecarIndex && bytes<cold);
                }
            }
        }
    }
}
#endif
// Use one badge clock through four train rides, including a tick wrap at
// midnight. Each exchange can also contain a fix from a previous ride.
static void sparseTransfers(int day,std::initializer_list<BoardDirectory::Row> tickets){
    ZoneLatch zone;
    phone::PhoneHistory history;
    auto tick=[day](int64_t utc){return uint32_t(1000*(utc-stamp(0,0,day)));};
    auto blackout=[day](int64_t utc){return utc>=stamp(9,0,day) && utc<stamp(9,55,day);};
    unsigned bytes=0;
    phone::Reply previous;
    unsigned changes=0,frames=0,positions=0,delayed=0,transfers=0,blackouts=0;
    int offset=60;
    unsigned coldLeads=0,trackedLeads=0;
    for(const auto& row:tickets){
        const int64_t start=row.pick.observed;
        if(previous.position()){
            assert(journey.select(1,tick(start)) && !journey.manual && !journey.passage.ready());
            previous.age=uint32_t(1000*start-previous.stamp());
            previous.utcMs=start*1000;previous.at=tick(start);
            assert(history.currentTrip(previous,tick(start)) && !history.insert(previous));
            ++transfers;
        }else{
            journey.reset();journey.bind(atlas.timetableId());history.resetTrip(tick(start));
        }
        atlas.beginFrame();assert(journey.fromStation(atlas.rideFiles(),row.pick,start*1000,tick(start)));end();
        auto& path=journey.passage;assert(path.ready());
        auto key=journey.pinned();auto plan=path.branch(0).plan();
        unsigned search=0,found=0,first=0,continued=0,leader=0;
        static CardJourney tracked;
        tracked.reset();
        auto geo=[&](int64_t at,bool cached){
            unsigned i=0;
            while(i+1<plan.n && at>=plan.arr(i+1))++i;
            float chain=plan.stop(i).chain,speed=0;
            if(i+1<plan.n && at>plan.dep(i)){
                auto run=plan.profile(i).at(at-plan.dep(i));
                chain+=run.metres;speed=run.mps;
            }
            auto point=path.trace({0,1,0},chain);
            double lat=RailChart::latitude(point.p);
            float east=point.d.x*cosf(lat*.017453293f)/.680720869f;
            return sd::ReceiverEpoch{int32_t(lround(lat*1e5)),int32_t(lround(RailChart::longitude(point.p)*1e5)),
                at,tick(at),speed*3.6f,12,true,0,cached,east,point.d.y};
        };
        // A ten-minute sampling interval alone can miss the busiest cells
        // near a terminus. Also try booting at each moving minute in isolation.
        static MovingSearch index;
        unsigned checked=0,listed=0,empty=0;
        for(int64_t at=start+60;at<row.arr;at+=60){
            auto fix=geo(at,false);if(!MovingSearch::directed(fix))continue;
            ++checked;index.reset();
            atlas.beginFrame();auto files=atlas.rideFiles();
            assert(lookup.begin(files));
            TrainPage page;
            if(index.find(lookup,files,fix,nullptr)){
                assert(index.page(lookup,0,page,true));
                for(unsigned j=0;j<page.n;++j)
                    if(ridebook::sameRun(page.trains[j].key(),key)){++listed;break;}
            }else ++empty;
            end();
        }
        printf("Minute sweep %s: %u moving, %u first page, %u empty\n",row.train,checked,listed,empty);
        assert(!empty && (!checked || listed));
        if(feed.parisMinute==december.parisMinute)assert(checked && listed==checked);
        auto deliver=[&](int64_t utc,int age){
            auto fix=geo(utc-age,age>0);
            phone::Reply r;r.utcMs=1000*utc;r.at=tick(utc);r.radius=18;r.age=age*1000;r.complete=true;
            assert(r.stamp()==fix.stamp() && r.tick()==fix.ms && history.currentTrip(r,r.at));
            assert(history.insert(r) && !history.insert(r));
            auto visits=journey.visits();
            journey.add(fix);atlas.beginFrame();journey.tick(r.at,atlas.rideFiles());end();
            assert(!journey.error && journey.manual && ridebook::sameRun(key,journey.pinned()));
            if(age){++delayed;assert(journey.visits()==visits);}
            else{
                ++positions;previous=r;
                zone.handset(zones.locate(48.88,2.35),false); // handset stays on departure time
                zone.fix(zones.locate(fix.lat*1e-5,fix.lon*1e-5),utc);
                if(MovingSearch::directed(fix)){
                    // Independent cold start at each moving observation.
                    // Give this reader only the fix, never the selected ticket.
                    static CardJourney trial;
                    trial.reset();trial.add(fix);++search;
                    atlas.beginFrame();trial.tick(fix.ms,atlas.rideFiles());end();
                    assert(!trial.manual && !trial.visits() && !trial.stops.n);
                    if(trial.page.n && !strcmp(trial.page.trains[0].label,row.train))++first;
                    for(unsigned j=0;j<trial.page.n;++j)
                        if(ridebook::sameRun(trial.page.trains[j].key(),key))++found;
                    // Give a second reader the sequence, with the same gaps.
                    tracked.add(fix);atlas.beginFrame();tracked.tick(fix.ms,atlas.rideFiles());end();
                    assert(!tracked.manual && !tracked.visits() && tracked.page.n && !tracked.error);
                    continued+=!strcmp(tracked.page.trains[0].label,row.train);
                    leader+=!strcmp(tracked.choice.label,row.train);
                }
            }
        };
        unsigned here=positions;
        for(int64_t utc=start;utc<=row.arr;utc+=15){
            bool fresh=(utc-start)%600==0;
            // Deliberately lose reception across the Channel, including the border.
            if(blackout(utc)){fresh=false;++blackouts;}
            if(fresh){
                if(utc-start>=1200 && !blackout(utc-750))deliver(utc,750);
                deliver(utc,0);
            }
            MapEstimate e;ridebook::PositionDensity law;
            assert(path.position(e,law,tick(utc)) && e.visible() && law.total>0);
            bytes+=checkSnapshot(path,e);
            assert(std::isfinite(e.train.point.chain) && std::isfinite(e.train.positionSpread));
            int id=path.localZone(zones,zone,utc,e,!fresh);
            int next=zones.offset(id,utc);
            if(next!=offset){++changes;offset=next;}
            ++frames;
        }
        assert(positions>here && (!search || found));
        // The first observation on a shared track can be ambiguous.
        // On this on-time fixture the remaining sequence resolves the service.
        if(feed.parisMinute==december.parisMinute)assert(leader+1>=search);
        coldLeads+=first;trackedLeads+=continued;
        printf("Continuity %s: first service %u, displayed %u of %u\n",row.train,continued,leader,search);
        printf("Transfer %s: %u phone positions, %d min offset, %u offset changes, first/top page/trials %u/%u/%u\n",
               row.train,positions-here,offset,changes,first,found,search);
    }
    printf("Transfers to Dec %d: %u changes, %u frames, %u late fixes, %u gap frames, %u forecast bytes\n",day,transfers,frames,delayed,blackouts,bytes);
    assert(transfers==3 && blackouts && delayed && offset==0 && changes==1);
    assert(trackedLeads>=coldLeads);
    journey.reset();
}
static void boardingWithoutFix(){
    if(!atlas.rideFiles().refs->keyboard.bytes)return;
    using R=ridebook::Relation;
    BoardDirectory dir;
    auto first=mounts;
    atlas.beginBoard();assert(dir.begin(atlas.rideFiles()));end();
    if(quickAtlas.len)assert(mounts==first);else assert(mounts>first);
    // The current cache can rerank an older SD keyboard. Preserve site IDs
    // and check the accelerated searches against the complete ranked table.
    if(quickAtlas.len){
        auto fast=quickAtlas;quickAtlas={};
        StationKeys original;
        atlas.beginBoard();assert(original.begin(atlas.rideFiles()));end();
        quickAtlas=fast;
        for(unsigned id=0;id<dir.size();++id){
            assert(original.lat(id)==dir.lat(id) && original.lon(id)==dir.lon(id) && !strcmp(original.name(id),dir.name(id)));
            if(id%7==0)dir.add(id);
        }
        dir.aliases();
        for(const auto* q:{"","z","l","a"," ","st","lo","er","4","la"," z","ve","lon","bad","nce","paris nord","sud","zurich","port","st pancras","brux","koeln","genova","basel","nice","lyon","ni","ly","nice ville","sch","ss","tgv","biel"," d","ul","waterloo","a fictitious name"}){
            for(bool onward:{false,true}){
                uint16_t a[512],b[512];auto n=dir.search(q,onward,a);
                assert(n==dir.search(q,onward,b,512,false) && std::equal(a,a+n,b));
            }
        }
        dir.clearReach();
        auto ref=atlas.rideFiles().refs->index;
        assert(quickLayer("KEY2",ref).len);
        uint16_t hits[325];
        unsigned count=dir.search("nice",false,hits);
        assert(count && !strcmp(dir.name(hits[0]),"Nice-Ville"));
        unsigned augustin=0;
        for(unsigned j=0;j<count;++j)augustin+=strstr(dir.name(hits[j]),"Augustin")!=nullptr;
        assert(augustin==1);
        assert(dir.search("lyon",false,hits) && !strcmp(dir.name(hits[0]),"Paris Gare de Lyon"));
        ref.hash[1]=ref.hash[1]=='0'?'1':'0';
        assert(!quickLayer("KEY2",ref).len && !quickLayer("KIX1",ref).len);
    }

    printf("Station directory: %u sites\n",dir.size());assert(dir.size()>40000);
#ifdef H752_SD_FAST
    packedBoards(dir);
#endif
    auto station=[&](const char* q,bool onward){
        uint16_t hits[325];
        unsigned n=dir.search(q,onward,hits,325);
        printf("%s (%u):",q,n);for(unsigned i=0;i<std::min(n,4u);++i)printf(" %s;",dir.name(hits[i]));
        puts("");assert(n);
        return unsigned(hits[0]);
    };
    auto board=[&](const char* from,const char* to,int64_t utc,const char* train,R relation=R::Here,unsigned button=0){
        auto before=mounts;auto id=station(from,false);assert(before==mounts);
        auto bytes=atlas.readBytes;
        atlas.beginBoard();assert(dir.scan(lookup,atlas.rideFiles(),id,utc,relation,button));end();
        before=mounts;auto dest=station(to,true);
        assert(!dir.near(id,dest) || relation==R::Next);
        dir.filter(dest,zones);
        printf("From/To %s: %u departures, %u options, %u bytes\n",train,dir.departures(),dir.n,atlas.readBytes-bytes);
        auto row=std::find_if(dir.rows,dir.rows+dir.n,[&](auto& r){return !strcmp(r.train,train);});
        if(row==dir.rows+dir.n)for(unsigned j=0;j<dir.n;++j)printf("  %s\n",dir.rows[j].train);
        assert(row!=dir.rows+dir.n && mounts==before);
        auto p=row->pick;
        assert(p.delay.valid() && p.observed==utc && p.relation==relation);
        if(!strcmp(train,"9015") && relation!=R::Next){
            assert(row->departureClock==9*3600+60u*feed.parisMinute && row->arrivalClock==10*3600+1800);
        }
        journey.reset();journey.bind(atlas.timetableId());uint32_t t=UINT32_MAX-9000;
        if(relation==R::Here && !strcmp(train,"9015")){
            journey.add({4888030,235500,utc-180,t-180000,0,9});
            atlas.beginFrame();journey.tick(t-180000,atlas.rideFiles());end();
            assert(journey.radio.sample(t-60000,0,3,15,0,0,0));
        }
        atlas.beginFrame();assert(journey.fromStation(atlas.rideFiles(),p,utc*1000,t));end();
        assert(journey.manual && journey.page.total==1 && journey.page.n==1 && !journey.visits() && !journey.stops.n);
        assert(!strcmp(journey.choice.label,train) && journey.passage.ready());
        auto m=mounts;MapEstimate marker;ridebook::PositionDensity law;
        assert(journey.passage.position(marker,law,t) && marker.visible() && marker.scheduleOnly);
        checkSnapshot(journey.passage,marker);
        assert(!journey.passage.active().anchor.fix.utc);
        char desc[66];journey.footer(desc,zones,t);puts(desc);
        if(relation==R::Here)assert(marker.train.point.platform);
        if(!strcmp(train,"9015") && relation==R::Here){
            auto& b=journey.passage.active();
            auto at=[&](unsigned sec){
                auto q=b.query(t+sec*1000);assert(q.valid() && q.estimate.point.chain==q.density->median());
                return q.estimate;
            };
            auto start=at(600),gap=at(1800);
            assert(!start.reports && !gap.reports);
            assert(start.point.chain>0 && gap.point.chain>start.point.chain && gap.positionSpread>start.positionSpread);
            auto& path=journey.passage;int fr=zones.locate(48.88,2.35);
            auto london=journey.choice.to.utc;
            assert(path.position(marker,law,t+1000*(london-utc)) && law.n==1);
            // Put half the mass at each station. The clock must hold Paris
            // until the border crossing is clear from the whole law.
            for(int i=0;i<law.N/2;++i)law.paths[0].x[i]=0;
            ZoneLatch latch;assert(latch.fix(fr,utc));
            assert(path.localZone(zones,latch,london-20,marker,true)==fr);
            assert(path.position(marker,law,t+1000*(london-utc)));
            auto uk=path.localZone(zones,latch,london,marker,true);
            assert(zones.offset(fr,london)==60 && zones.offset(uk,london)==0);
            GpsClock clock;clock.known=true;char text[6];clock.format(text,london,zones.offset(uk,london));
            assert(!strcmp(text,"10:30"));
            // One isolated fix agrees with the displayed zone. The
            // confirmed GPS latch still needs a second distinct second.
            assert(!latch.fix(uk,london) && latch.id==fr);
            assert(path.localZone(zones,latch,london,marker,false)==uk);
            assert(latch.fix(uk,london+1) && latch.id==uk && latch.projected<0);
        }
        if(relation==R::Here){
            // Run from boarding to the final call with no SD, receiver or
            // phone. In particular a station estimate cannot refill a route.
            auto& service=journey.choice;auto& b=journey.passage.active();auto plan=b.plan();
            printf("Offline %s: %u/%u calls from %s to %s, %u bytes\n",train,plan.n,
                   service.run.count-service.match.at.seq,journey.passage.stop(0)->name,
                   journey.passage.stop(plan.n-1)->name,atlas.readBytes-bytes);
            assert(plan.n+service.match.at.seq==service.run.count);
            assert(plan.publishedArr(plan.n-1)==service.to.utc);
            int32_t duration=service.to.utc-utc;
            float prior=-1;
            for(int32_t elapsed=0;elapsed<=duration+1800;elapsed+=60){
                assert(journey.passage.position(marker,law,t+1000*elapsed));
                auto f=marker.train.point;
                assert(f.ok && marker.visible() && law.n && marker.scheduleOnly);
                assert(f.chain+.1f>=prior);prior=f.chain;
                for(unsigned j=0;j+1<plan.n;++j){
                    if(utc+elapsed<plan.dep(j) && !(plan.flags(j)&6))assert(f.chain<=plan.stop(j).chain+.1f);
                }
            }
            assert(marker.train.point.platform && marker.train.point.next==int(plan.n)-1);
            assert(!journey.visits() && !journey.stops.n && !b.anchor.fix.utc);
            if(!strcmp(train,"9015")){
                auto xy=journey.passage.trace({0,1,0},0).p;
                auto firstFix=sd::ReceiverEpoch{int32_t(lround(RailChart::latitude(xy)*1e5)),
                    int32_t(lround(RailChart::longitude(xy)*1e5)),utc-180,t-180000,0,9};
                journey.passage.observe(firstFix);assert(!b.anchor.fix.utc);
                firstFix.utc=utc;firstFix.ms=t;journey.passage.observe(firstFix);
                assert(b.anchor.fix.utc==utc && journey.passage.position(marker,law,t) && !marker.scheduleOnly);
            }
        }
        assert(mounts==m);
        if(relation==R::Here)railContext(journey.passage,journey.choice,t);
        if(relation==R::Here && !strcmp(train,"9015")){
            // A choice can reconstruct a timetable after a motion delivery.
            // Compare both orders across tick wrap and retry on the new clock.
            phone::RollingBatch batch;batch.count=3;batch.request=41;batch.phoneEnd=6000;batch.end=t+201000;
            std::fill_n(batch.scores,3,100);
            ridebook::PositionDensity expected;
            for(bool before:{false,true}){
                journey.reset();journey.bind(atlas.timetableId());
                if(before)assert(!journey.roll(batch,nullptr));
                atlas.beginFrame();assert(journey.fromStation(atlas.rideFiles(),p,utc*1000+210000,t+210000));end();
                if(!before)assert(journey.roll(batch,nullptr)==7);
                else for(unsigned i=0;i<batch.count;++i)assert(journey.motionPending() && journey.resumeMotion());
                assert(!journey.motionPending() && !journey.resumeMotion());
                auto& path=journey.passage;auto& b=path.active();
                auto state=b.trip.joint.find(b.trip.selected);
                assert(state && state->logGain()!=0 && !state->reports && b.trip.joint.at==batch.end);
                assert(!b.anchor.fix.utc && !journey.visits());
                auto revision=path.revision();assert(!journey.roll(batch,nullptr) && path.revision()==revision);
                assert(path.position(marker,law,t+240000));
                if(!before)expected=law;
                assert(law.n && law.n==expected.n);
                for(unsigned k=0;k<law.n;++k){
                    auto &a=law.paths[k],&b=expected.paths[k];assert(a.mass==b.mass);
                    for(int i=0;i<=law.N;++i)assert(a.x[i]==b.x[i] && a.law.at(i)==b.law.at(i));
                }
            }
        }
        assert(journey.select(1,t) && !journey.manual && !journey.passage.ready() && !journey.list.n);
        // Delivery after the millis wrap must use the measurement side of the change.
        sd::ReceiverEpoch late{4888030,235500,utc-30,t-30000,45,11,true,0,true};
        journey.add(late);assert(!journey.hasWork());
        late.ms=t+10000;late.utc=utc+10;journey.add(late);assert(journey.hasWork());
        return *row;
    };
    // Exercise both adjacent service dates. The sleeper starts on the previous day.
    for(int day=16;day<=(feed.parisMinute==december.parisMinute?17:16);++day){
        auto channel=board("paris nord","pancras",stamp(8,feed.parisMinute-2,day),"9015");
        board("paris nord","pancras",stamp(8,42,day),"9015",R::Previous,2);
        board("st pancras international","pancras",stamp(10,25,day),"9015",R::Next);
        auto night=board("nice ville","paris austerlitz",stamp(17,58,day-1),"5772");
        auto local=board("st pancras","farringdon",stamp(10,40,day),feed.tl);
        auto south=board("london waterloo","portsmouth",stamp(10,58,day),feed.sw);
        sparseTransfers(day,{night,channel,local,south});
    }
    board("luzern","brienz",stamp(14,4,12),"LIX 2930");
    journey.reset();
}
// A synthetic southbound fix outside Clapham Junction. Two publishers
// give different arrival times for one departure. Keep their row numbers
// and weights while allocating the route windows to different services.
#include "test_search_window.h"
#include <thread>
static void bothClocks(ClockBatch& b){
    std::thread worker([&]{b.run();});
    b.run();worker.join();
}
static void dualClocks(CardPassage& path,uint32_t now){
    auto ages={0u,31000u,137500u,420000u,1200000u};
    auto revision=path.revision();
    for(auto age:ages){
        MapEstimate first,second,spare;
        ridebook::PositionDensity a,b;
        path.dispatch=nullptr;
        assert(path.position(first,a,now+age,nullptr,false));
        phone::Decision request;request.gps=100;request.risk=100;
        auto window=phone::SearchWindow::field();
        auto serial=window.best(path,first,request,now+age,20);
        // Evict the same-tick cache so the second pass does real work.
        assert(path.position(spare,b,now+age+1,nullptr,false));
        path.dispatch=bothClocks;
        assert(path.position(second,b,now+age,nullptr,false));
        auto parallel=window.best(path,second,request,now+age,20);
        assert(serial.reviewed==parallel.reviewed && serial.wait==parallel.wait && serial.saving==parallel.saving &&
               serial.exit==parallel.exit && serial.departure==parallel.departure);
        assert(a.n==b.n && a.total==b.total && a.partial==b.partial);
        assert(first.pose.p.x==second.pose.p.x && first.pose.p.y==second.pose.p.y);
        assert(first.train.meanSpeed==second.train.meanSpeed && first.train.positionSpread==second.train.positionSpread);
        for(unsigned j=0;j<a.n;++j){
            auto& x=a.paths[j];auto& y=b.paths[j];
            assert(ridebook::sameRun(x.key,y.key) && x.mass==y.mass && x.alternate==y.alternate);
            for(int i=0;i<=a.N;++i)assert(x.x[i]==y.x[i] && x.law.at(i)==y.law.at(i));
        }
    }
    path.dispatch=nullptr;
    assert(path.revision()==revision);
}
static void sharedDeparture(){
    if(feed.parisMinute!=december.parisMinute)return;
    journey.reset();
    static FlightRow buffer[RouteAudit::Slots];
    RouteAudit audit;audit.buffer=buffer;journey.passage.audit=&audit;
    float course=195*.017453293f;
    sd::ReceiverEpoch fix{5146000,-17300,stamp(15,8,17)+15,60000,85,40,true,0,false,sinf(course),cosf(course)};
    fix.request=0xabcdef01;
    journey.add(fix);
    // Pause well inside moving discovery, after remember() has consumed
    // this receiver epoch. A retry must give the same one bootstrap row.
    static unsigned calls,starts;
    calls=starts=0;fakeMs=UINT32_MAX-40;fakeMsStep=1;
    atlas.beginFrame();atlas.service=[](){
        assert(journey.phase==CardJourney::Scanning);return ++calls<35;
    };
    assert(!journey.tick(fix.ms,atlas.rideFiles()) && atlas.rideFiles().interrupted());end();
    assert(!journey.error && journey.hasWork() && !journey.page.n && !journey.passage.ready());
    assert(journey.phase==CardJourney::Idle && !atlas.service && audit.pending);
    // A held picker keeps the pending search without spinning the reader.
    assert(!journey.hasWork(true) && !journey.tick(fix.ms,atlas.rideFiles(),true));
    assert(journey.hasWork() && journey.phase==CardJourney::Idle);
    audit={};audit.buffer=buffer;
    atlas.beginFrame();atlas.service=[](){
        if(journey.phase==CardJourney::Starting){assert(!journey.passage.ready());++starts;}
        return true;
    };
    assert(journey.tick(fix.ms,atlas.rideFiles()));end();fakeMsStep=0;
    assert(starts && journey.phase==CardJourney::Idle && !journey.hasWork());
    auto& p=journey.page;auto& paths=journey.passage;
    unsigned proposed=0,ranked=0,window=0,launch=0,bootstrap=0,summaries=0;
    uint16_t expected=0,shadow=0;
    p.requestWidth(&expected);
    for(unsigned i=0;i<audit.pending;++i){
        auto& r=buffer[i];assert(r.tod==i+1);
        if(r.kind==FlightRow::Offers){
            if(r.flags==1)proposed+=r.listed;
            if(r.flags==2)for(unsigned j=0;j<r.listed;++j){
                unsigned bits=((uint8_t*)&r)[24+15*j+14];
                if(bits&4)shadow|=1u<<ranked;
                if(ranked==1)assert(bits>>4==1);
                ++ranked;
            }
        }
        if(r.kind==FlightRow::Window && r.groups)++window;
        if(r.kind==FlightRow::Odds){
            if(r.flags==RouteAudit::Launch)++launch;
            if(r.flags==RouteAudit::PhoneFix && (r.sigma&RouteAudit::Bootstrap)){
                RouteAudit::Change change;std::memcpy(&change,(uint8_t*)&r+24,sizeof change);
                assert(change.request==fix.request && change.tick==fix.ms && change.before==change.after);
                ++bootstrap;
            }
        }
        if(r.kind==FlightRow::Search && r.flags==(128|RouteAudit::Moving)){
            assert(r.age==p.total && r.groups==2 && r.view==p.requestWidth() && uint32_t(r.x)==fix.request);
            ++summaries;
        }
    }
    assert(proposed==p.total && ranked==p.n && window==2 && launch==1 && bootstrap==1 && summaries==1);
    assert(shadow==expected && (shadow&7)==5); // second feed shares the first departure
    assert(p.n>=3 && p.total>=p.n && p.secondWindow()==2);
    auto& a=p.trains[0];auto& b=p.trains[1];auto& c=p.trains[2];
    assert(a.source!=b.source && !strcmp(a.label,b.label) && strcmp(a.label,c.label));
    assert(a.next.utc!=b.next.utc && a.departure==b.departure);
    assert(paths.competing() && paths.incomplete() && ridebook::sameRun(paths.branch(0).trip.selected,a.key()));
    assert(ridebook::sameRun(paths.branch(1).trip.selected,c.key()));
    auto pair=p;pair.n=2;assert(pair.secondWindow()==1);
    pair.n=3;pair.trains[1].departure+=60;assert(pair.secondWindow()==1);
    auto rev=paths.revision();auto reads=mounts;
    assert(!paths.prepareCandidates(atlas.rideFiles(),lookup,p,false));
    pair=p;std::swap(pair.trains[1],pair.trains[2]);
    assert(pair.secondWindow()==1 && !paths.prepareCandidates(atlas.rideFiles(),lookup,pair,false));
    assert(paths.revision()==rev && mounts==reads);
    // Adjust the initial log odds once. A repeat lookup preserves the
    // posterior. An equal and opposite observation restores the old odds.
    auto other=b.key();float w=paths.primaryWeight();
    auto again=fix;again.utc+=8;again.ms+=8000;again.kmh+=10;
    auto changes=audit.changes;paths.observe(again);auto fresh=paths.primaryWeight();
    paths.observe(again);assert(audit.changes==changes+1 && paths.primaryWeight()==fresh);
    auto absent=p.trains[0];
    paths.prepare({},lookup,absent,true,true);
    auto& failure=buffer[audit.pending-1];
    assert(failure.kind==FlightRow::Window && failure.flags==RouteAudit::NoLayer && !failure.groups);
    paths.audit=nullptr;journey.reset();
    using Gate=ridebook::RouteWeight;
    constexpr Gate::Stump node{Gate::Speed,100,-1024,1024};
    journey.routeWeight(&node,1);journey.add(fix);
    atlas.beginFrame();assert(journey.tick(fix.ms,atlas.rideFiles()));end();
    float changed=paths.primaryWeight();
    assert(paths.competing() && changed<w && fabsf(changed-Gate::mass(w,-.5f))<.00001f);
    assert(!paths.prepareCandidates(atlas.rideFiles(),lookup,p,false,.5f) && paths.primaryWeight()==changed);
    paths.relativeLogGain(.5f,0);assert(fabsf(paths.primaryWeight()-w)<.00001f);
    // The alternate publication can still be selected and must be
    // exclusive, even when it came from a different table.
    assert(journey.select(CardJourney::FirstTrain+1,fix.ms+1000));
    atlas.beginFrame();journey.tick(fix.ms+1500,atlas.rideFiles());end();
    assert(journey.manual && journey.page.total==1 && paths.ready() && !paths.competing());
    assert(ridebook::sameRun(paths.active().trip.selected,other));
    journey.routeWeight(nullptr,0);journey.reset();

    // Exercise the same live filter as the USB probe. The evidence
    // journal has one comparison per peer and one roster per search.
    paths.serviceBudget(CardPassage::Limit);
    audit={};audit.buffer=buffer;paths.audit=&audit;
    journey.add(fix);
    atlas.beginFrame();assert(journey.tick(fix.ms,atlas.rideFiles()));end();
    auto wide=p;
    unsigned n=paths.branches();
    assert(n>=3 && n==wide.requestWidth() && !audit.lost);
    auto& roster=buffer[audit.pending-2];
    assert(roster.kind==FlightRow::Roster && roster.listed==n-2 && roster.station==paths.generation());
    assert(buffer[audit.pending-1].groups==n);
    float sum=0;
    for(unsigned i=0;i<n;++i)sum+=paths.probability(i);
    assert(fabsf(sum-1)<.00001f);
    MapEstimate mark;ridebook::PositionDensity law;
    assert(paths.position(mark,law,fix.ms+3000,nullptr,false) && mark.visible());
    checkSnapshot(paths,mark);
    searchWindow(paths,mark,fix.ms+3000);
    dualClocks(paths,fix.ms+3000);
    float gain[CardPassage::Limit]={};gain[n-1]=30;
    auto last=paths.probability(n-1);
    paths.receptionGain(gain,false,fix.ms+4000,false,0);journey.refreshWinner();
    assert(paths.probability(n-1)>last && ridebook::sameRun(journey.choice.key(),paths.branch(n-1).trip.selected));
    for(unsigned i=1;i<n;++i)assert(buffer[audit.pending-n+i].view==(n<<4|i));
    // A lower effective count may use any subset of the loaded keys.
    // The series of likelihoods must remain reversible across refresh.
    auto fewer=wide;
    fewer.n=fewer.secondWindow()+1;
    assert(fewer.requestWidth()==2);
    float boosted=paths.probability(n-1);
    rev=paths.revision();reads=mounts;
    assert(!paths.prepareCandidates(atlas.rideFiles(),lookup,fewer,false));
    assert(paths.revision()==rev && mounts==reads && paths.branches()==n && paths.probability(n-1)==boosted);
    gain[n-1]=-30;
    paths.receptionGain(gain,false,fix.ms+5000,false,0);
    assert(fabsf(paths.probability(n-1)-last)<.00001f);
    assert(!paths.prepareCandidates(atlas.rideFiles(),lookup,wide,false) && paths.revision()==rev);
    // Slot zero has no usable range. Its probability stays fixed while
    // the two other clocks exchange mass. The reverse ratio restores it.
    float ranges[CardPassage::Limit]={};
    float prior=paths.probability(0),a1=paths.probability(1),a2=paths.probability(2);
    ranges[1]=.5f;ranges[2]=2;
    paths.signalGain(ranges,RouteAudit::Ranges,{fix.ms+5200});
    assert(fabsf(paths.probability(0)-prior)<.00001f);
    assert(fabsf(paths.probability(2)/paths.probability(1)-4*a2/a1)<.0001f);
    std::swap(ranges[1],ranges[2]);paths.signalGain(ranges,RouteAudit::Ranges,{fix.ms+5400});
    assert(fabsf(paths.probability(2)-a2)<.00001f);
    // Simulate missing clock support for the overwhelmingly likely train.
    // The projected law must survive underflow on all other branches.
    std::fill_n(gain,n,0.f);gain[0]=200;
    paths.receptionGain(gain,false,fix.ms+5600,false,0);
    assert(!paths.probability(1));
    auto& cold=paths.branch(0);cold.start(cold.trip.selected,false);
    assert(paths.position(mark,law,fix.ms+5700,nullptr,false) && mark.visible());
    assert(law.partial && law.omittedMass>.99f);
    checkSnapshot(paths,mark);
    auto coarse=fix;coarse.kmh=NAN;coarse.sigmaM=400;
    assert(paths.provider(coarse,.25f) && !cold.anchor.fix.utc);
    // A manual selection from the second publisher stays exclusive.
    assert(journey.select(CardJourney::FirstTrain+1,fix.ms+6000));
    atlas.beginFrame();journey.tick(fix.ms+6500,atlas.rideFiles());end();
    assert(journey.manual && paths.ready() && !paths.competing() && paths.branches()<=2);
    assert(ridebook::sameRun(paths.active().trip.selected,other));

    // An exhausted heap still leaves the first two windows usable.
    journey.reset();
    paths.serviceBudget(CardPassage::Limit,[](size_t)->void*{return nullptr;});
    unsigned start=audit.pending;
    atlas.beginFrame();assert(paths.prepareCandidates(atlas.rideFiles(),lookup,wide,false));end();
    assert(paths.branches()==2 && paths.incomplete() && !audit.lost);
    assert(std::any_of(buffer+start,buffer+audit.pending,[](auto& r){
        return r.kind==FlightRow::Window && r.flags==RouteAudit::Memory && r.sigma==2;
    }));
    // Retry an optional read after a receiver, a network observation
    // and a two-satellite epoch. Neither failure nor subsequent growth
    // may condition either of the original clocks a second time.
    paths.observe(fix,true);
    auto sample=journey.providers.add({fix.stamp(),fix.ms,888,fix.lat*100,fix.lon*100,300,true});
    assert(sample);journey.providers.condition(paths);assert(sample->used==3);
    ridebook::pixel::RangeObservation pairObs[2];
    pointSignals(journey.ranges.filter,paths,0,paths.forecast(fix.ms).chain+50,pairObs);
    assert(journey.ranges.keep(fix.stamp()+500,fix.ms+500,UINT32_MAX,pairObs,2));
    assert(journey.useRange() && !journey.useRange());
    paths.relativeLogGain(-.35f,0);
    auto old=paths.generation(),original=paths.branch(0).trip.revision,second=paths.branch(1).trip.revision;
    float ratio=paths.probability(0)/paths.probability(1);
    atlas.beginFrame();assert(!paths.prepareCandidates(atlas.rideFiles(),lookup,wide,false));end();
    assert(paths.generation()==old && paths.branches()==2 && paths.probability(0)/paths.probability(1)==ratio);
    paths.serviceBudget(CardPassage::Limit);
    // Run the real projection between reads. No frame may see a partial
    // set of newly loaded clocks or a change to the original posterior.
    static unsigned samples;static float before;
    samples=0;before=paths.primaryWeight();fakeMsStep=1;
    atlas.beginFrame();atlas.service=[](){
        auto& current=journey.passage;
        assert(current.branches()==2 && current.primaryWeight()==before && current.incomplete());
        MapEstimate pose;ridebook::PositionDensity density;
        assert(current.position(pose,density,66200,nullptr,false) && pose.visible());
        assert(pose.axes.dated==2 && density.partial);++samples;return true;
    };
    assert(paths.prepareCandidates(atlas.rideFiles(),lookup,wide,false));end();fakeMsStep=0;
    assert(samples && paths.generation()==old && paths.branches()==n);
    int64_t previous[2]{};paths.extend(2,fix,previous);
    journey.providers.condition(paths);
    assert(sample->used==(1u<<n)-1 && journey.useRange() && !journey.useRange());
    assert(paths.branch(0).trip.revision==original && paths.branch(1).trip.revision==second);
    assert(fabsf(paths.probability(0)/paths.probability(1)-ratio)<.00001f);
    assert(!audit.lost);
    paths.audit=nullptr;
    // The railway near a competing service is not evidence that every
    // other train follows its retained alignment. Check the marginal
    // after a selective, strong report, and recovery on the shared rail.
    paths.branchNoise(BranchNoise::jointTrial());
    float high=0,low=1;
    auto away=fix;
    for(unsigned i=0;i<n && high-low<.9f;++i){
        auto& b=paths.branch(i);auto c=b.tt.anchors[b.tt.stations-1].chain;
        auto at=paths.trace({int(i),1,0},c*.75f).p;
        away.utc+=600;away.ms+=600000;away.sigmaM=6;away.networkM=3;
        away.lat=lround(RailChart::latitude(at)*1e5);away.lon=lround(RailChart::longitude(at)*1e5);
        paths.observe(away,true);
        float sum=0;high=0;low=1;
        for(unsigned j=0;j<n;++j){
            auto p=paths.localGiven(j);
            high=std::max(high,p);low=std::min(low,p);
            sum+=p*paths.probability(j);
        }
        assert(fabsf(sum-paths.localProbability())<.00001f);
    }
    assert(high>.9f && low<.1f);
    auto back=fix;back.utc=away.utc+600;back.ms=away.ms+600000;back.networkM=5;
    paths.observe(back,true);
    assert(paths.localProbability()<.05f);
    paths.branchNoise({});paths.serviceBudget(2);journey.reset();
}
static void live(const std::string& assets){
    auto tree=data(assets+"/zones_flash.bin");std::vector<uint8_t> scratch(WorldZones::Scratch);
    assert(zones.begin(tree.data(),tree.size(),scratch.data(),[](uint8_t* d,size_t n,const uint8_t* b,size_t len){
        return tinfl_decompress_mem_to_mem(d,n,b,len,TINFL_FLAG_PARSE_ZLIB_HEADER)==n;}));
    boardingWithoutFix();
    binding::keyboard();
    binding::replayRide(assets);
    binding::singlePhoneFix();
    binding::exercise();
    journey.bind(atlas.timetableId());sharedDeparture();uint32_t t=5000;
    auto sample=[&](int lat,int lon,int64_t utc,float v){
        journey.add({lat,lon,utc,t,v,8});atlas.beginFrame();auto update=journey.tick(t,atlas.rideFiles());end();t+=1000;return update;};
    auto stop=[&](int lat,int lon,int64_t utc,bool approach){
        if(approach)assert(!sample(lat,lon,utc-1,15));
        unsigned m=mounts;for(int s=0;s<8;++s)assert(!sample(lat,lon,utc+s,0));
        assert(mounts==m && sample(lat,lon,utc+8,0));assert(!journey.error && journey.list.n);};
    stop(4583210,903180,stamp(10,13,13),true);t+=470000;
    stop(4580900,907230,stamp(10,21,13),true);
    char text[66];journey.footer(text,zones,t);printf("Como: %s\n",text);
    assert(journey.stops.n==2 && journey.stops.visits[1].arrival_seen && journey.stops.visits[1].observed_ms()==8000);
    assert(journey.visits()==2 && journey.list.total==5 && strstr(text,"S10 25117") && strstr(text,"Como Camerlata") && strstr(text,"11:"));
    // The automatic footer now reports the same forward estimate as
    // the marker. The picker retains the last observed call delay.
    char expected[26];auto active=journey.passage.forecast(t);assert(active.ok);
    mapDelay(expected,active.delay,"~");
    assert(journey.choice.minutes()==7 && strstr(text,expected));
    {
        auto& path=journey.passage;
        printf("Automatic candidates: %u services, %u resident paths, p(1)=%.3f\n",
               journey.page.total,path.branches(),path.primaryWeight());
        assert(!journey.manual && path.competing() && path.branches()==2 && path.incomplete());
        auto m=mounts;float w=path.primaryWeight();
        auto first=path.branch(0).trip.selected,second=path.branch(1).trip.selected;
        assert(!ridebook::sameRun(first,second) && w>=.5f && w<1);
        assert(path.branch(0).anchor.fix.utc && path.branch(1).anchor.fix.utc);
        MapEstimate marker;ridebook::PositionDensity law;
        assert(path.position(marker,law,t) && law.partial && marker.hollow() && marker.queried);
        assert(!marker.speedKnown && marker.estimatedKmh()>=0);
        checkSnapshot(path,marker);
        assert(std::isfinite(marker.train.positionSpread) && marker.train.nearby>=0 && marker.train.nearby<=1.00001f);
        assert(!journey.page.trains[1].departure); // retain the terminal arrival
        float mass[2]={};
        for(unsigned j=0;j<law.n;++j){
            int k=marker.axes.origin[j].id;assert(k==0 || k==1);
            assert(ridebook::sameRun(law.paths[j].key,k?second:first));
            mass[k]+=law.paths[j].mass;
        }
        assert(fabsf(mass[0]-w)<1e-5f && fabsf(mass[1]-(1-w))<1e-5f);
        // A tunnel likelihood on the runner-up can change the favourite.
        // Leave the physical picker rows and their explicit meanings alone.
        phone::PhoneFusion link;
        auto at=t+120000;
        pointSignals(link,path,1,path.branch(1).query(at).estimate.point.chain);
        assert(link.ranges(path,at,-1) && path.primaryWeight()<w);
        path.relativeLogGain(0,10);journey.refreshWinner();
        assert(path.primaryWeight()<.5f && ridebook::sameRun(journey.list.service.guess,second));
        assert(ridebook::sameRun(journey.choice.key(),second) && ridebook::sameRun(journey.page.trains[0].key(),first));
        // A refresh of the same two services can change the order of the
        // proposals, but must retain the actual posterior in both windows.
        auto proposed=journey.page;
        auto revision=path.revision();float posterior=path.primaryWeight();
        for(unsigned i=0;i<2;++i){
            assert(!path.prepareCandidates(atlas.rideFiles(),lookup,proposed,false));
            assert(path.revision()==revision && path.primaryWeight()==posterior);
            assert(path.position(marker,law,t+10000) && marker.axes.origin[0].id==1);
            checkSnapshot(path,marker);
            std::swap(proposed.trains[0],proposed.trains[1]);
        }
        assert(mounts==m);
        // Replay one platform with coarse phone positions. The weak
        // speed conditions the current cells. Only the resolved departure
        // exports their disruption evidence to a new motion grid.
        auto test=std::make_unique<CardPassage>();
        test->branchNoise(BranchNoise::clockTrial());
        atlas.beginFrame();assert(test->prepareCandidates(atlas.rideFiles(),lookup,proposed,false));end();
        sd::ReceiverEpoch wait{4580900,907230,stamp(10,21,13),t,0,8};wait.phone=true;
        test->observe(wait,true);
        auto& clock=test->branch(0);
        auto atWait=clock.fusion.tuning().disruption.at;
        auto slow=wait;slow.utc+=2;slow.ms+=2000;slow.sigmaM=75;slow.kmh=3.6f;
        test->observe(slow);
        assert(clock.anchor.at==t && clock.trip.joint.at==slow.ms);
        assert(clock.fusion.tuning().disruption.at==atWait);
        auto fast=slow;fast.utc+=23;fast.ms+=23000;fast.kmh=43.2f;
        test->observe(fast);
        assert(clock.anchor.at==fast.ms && clock.anchor.mps>10);
        assert(clock.fusion.tuning().disruption.at==fast.ms);
        assert(journey.select(2,t) && journey.manual && journey.list.total==1);
        atlas.beginFrame();journey.tick(t+11000,atlas.rideFiles());end();
        assert(path.ready() && !path.competing() && path.position(marker,law,t+11000));
        for(unsigned j=0;j<law.n;++j)assert(ridebook::sameRun(law.paths[j].key,first));
    }
    // Two measured arrivals on the old service become a single platform
    // presence on the next one. Both dwells still belong to the same trip.
    t+=11000;
    auto arrival=journey.stops.visits[1];
    assert(journey.select(1,t) && !journey.manual && !journey.passage.ready());
    assert(journey.visits()==1 && journey.hasWork() && !journey.page.n);
    atlas.beginFrame();assert(journey.tick(t,atlas.rideFiles()));end();
    assert(journey.choice.presence && journey.list.n && journey.stops.n==2);
    assert(journey.stops.visits[1].arrival_seen && journey.stops.visits[1].observed_ms()==arrival.observed_ms());
    journey.reset();assert(!journey.visits() && !journey.list.n && !journey.manual && !journey.stops.transferred);
    stop(5153100,-12600,stamp(12,5,feed.ukDay),false);auto m=mounts;
    assert(journey.list.total==feed.london);
    for(unsigned i=0;i<200;++i){journey.footer(text,zones,t);assert(strlen(text)<=63 && !journey.hasWork());}
    assert(journey.select(4,t) && journey.manual && m==mounts && journey.list.total==1 && journey.page.total==1);
    assert(journey.select(1,t) && !journey.manual);
    atlas.beginFrame();assert(journey.tick(t,atlas.rideFiles()));end();
    assert(!journey.select(journey.rows()-1,t) && journey.changingPage());
    atlas.beginFrame();assert(journey.tick(t,atlas.rideFiles()));end();assert(journey.list.skipped==12);
    assert(journey.select(5,t) && journey.manual);journey.footer(text,zones,t);
    printf("London selected from page 2: %s\n",text);
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    ridebook::Timetable tt;
    drawTrains(ink,tt,journey.list,2,journey.pinned(),journey.message(),true,false,false,{},
        [](ridebook::RunKey k,const char*& name){return journey.route(k,name,zones);},true,true,true);
    preview::save(fb.data(),output,"london-picker");
    journey.bind("0000000000000000000000000000000000000000000000000000000000000000");
    assert(journey.list.n==1 && journey.manual && journey.visits()==1);
    journey.footer(text,zones,t);assert(strstr(text,"Selected: "));
    assert(journey.select(1,t) && !journey.manual && !journey.list.n && journey.hasWork());
    drawTrains(ink,tt,journey.list,0,journey.pinned(),journey.message(),true,false,false,{},nullptr,true,true,true);
    preview::save(fb.data(),output,"automatic-picker");
    drawConfirm(ink,binding::trip,tt,t,nullptr,&journey.stops);
    preview::save(fb.data(),output,"whole-trip");
    journey.reset();international();
}
static void drive(const std::vector<sd::ReceiverEpoch>& fixes){
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    Network net;atlas.invalidate();Page page{};
    auto prior=mounts,bytes=atlas.readBytes;
    unsigned redraws=0,loads=0,matches=0,frames=0,misses=0;
    field::V last{};
    for(auto& o:fixes){
        auto pos=book.project(o.lon*1e-5,o.lat*1e-5),v=pos-last;
        v.x*=cosf(o.lat*1.74532925e-7f)/.680720869f;
        float speed=o.kmh/3.6f,time=o.ms*.001f;
        float length=field::norm(v);v=length>0?v*(speed/length):field::V{};
        if(!frames)v={};
        net.observe({time,pos,v,o.sigmaM,true,speed});last=pos;
        if(net.due(o.ms)){
            atlas.beginFrame();++loads;if(!net.refresh(o.ms,atlas.trackFile()))++misses;end();
        }
        for(unsigned j=0;j<25;++j){
            auto m=mounts;field::Pose p;float t=time+j*.04f;
            bool matched=net.predict(t,p);assert(mounts==m);++frames;
            if(!matched)continue;
            if(j==0){
                for(int i=0;i<field::BeamSize;++i){
                    field::Component c;
                    if(!net.component(t,i,c))continue;
                    field::TraceSpan span;
                    for(int step=-60;step<=60;++step){
                        float shift=step*1.72f;
                        auto a=net.trace(c.origin,shift,nullptr),b=net.sweep(c.origin,shift,span);
                        assert(a.p.x==b.p.x && a.p.y==b.p.y && a.d.x==b.d.x && a.d.y==b.d.y &&
                               a.edge==b.edge && a.state==b.state);
                    }
                }
            }
            ++matches;auto pix=redraws?page.pixel(p.p):field::V{};
            if(!redraws || pix.x<82 || pix.x>458 || pix.y<240 || pix.y>814){
                field::Pose future;bool ok=net.predict(t+25,future);
                page=followPage(p,ok?future.p:p.p,false,redraws?&page:nullptr);
                atlas.beginFrame();assert(atlas.open(dem));
                auto stats=atlas.draw(dem,ink,page,false);
                end();assert(stats.tiles && stats.lines);++redraws;
                if(redraws==7)preview::save(fb.data(),output,"berlin");
            }
        }
    }
    printf("Berlin: %u/%u predictions on rail; %u map redraws, %u local graphs (%u misses), %u SD sessions, %u bytes\n",
           matches,frames,redraws,loads,misses,mounts-prior,atlas.readBytes-bytes);
    assert(matches*100>=frames*95 && !misses && mounts-prior<=redraws+loads && redraws<45);
}
static void movingStart(const std::vector<sd::ReceiverEpoch>& fixes,const CardTrain& target){
    // Power up in the middle of a run. Keep both the picker and a
    // delayed manual correction usable after loss of reception.
    static CardJourney rolling;
    rolling.reset();
    unsigned begin=fixes.size()/3;
    auto last=fixes[begin];
    assert(!MovingSearch::directed(last));
    assert(MovingSearch::directionLikelihood(-1,3)>0 && MovingSearch::directionLikelihood(-1,0)==1);
    assert(MovingSearch::directionLikelihood(.5f,3)>MovingSearch::directionLikelihood(-.5f,3));
    unsigned reads=atlas.readBytes;
    for(unsigned j=begin;j<begin+36 && !rolling.page.n;++j){
        last=fixes[j];rolling.add(last);
        atlas.beginFrame();rolling.tick(last.ms,atlas.rideFiles());end();
        assert(!rolling.visits() && !rolling.stops.n);
    }
    printf("Moving bootstrap: %u services, %u bytes, %u s after first fix\n",
           rolling.page.total,unsigned(atlas.readBytes-reads),unsigned(last.utc-fixes[begin].utc));
    assert(rolling.page.n && !rolling.manual && rolling.choice.moving && atlas.readBytes-reads<1300000);
    rolling.gap();unsigned selected=0;
    for(;;){
        auto& page=rolling.page;
        for(unsigned j=0;j<page.n;++j){
            auto& t=page.trains[j];assert(t.moving);
            if(ridebook::sameRun(t.key(),target.key()))selected=j+2;
        }
        if(selected || !page.more())break;
        assert(!rolling.select(page.n+2,last.ms+15000) && rolling.changingPage());
        atlas.beginFrame();assert(rolling.tick(last.ms+15000,atlas.rideFiles(),true));end();
        assert(!rolling.error);
    }
    assert(selected && rolling.select(selected,last.ms+15000) && rolling.manual);
    atlas.beginFrame();rolling.tick(last.ms+16000,atlas.rideFiles());end();
    MapEstimate marker;ridebook::PositionDensity law;
    assert(rolling.passage.position(marker,law,last.ms+16000) && marker.visible());
    assert(rolling.passage.active().anchor.fix.utc==last.utc && !rolling.visits());
    rolling.add(last); // queued on the old service before the transfer
    assert(rolling.select(1,last.ms+17000) && !rolling.manual && !rolling.hasWork());
    auto cached=last;cached.deferred=cached.phone=true;rolling.add(cached);
    assert(!rolling.hasWork() && !rolling.page.n && !rolling.passage.ready());
    assert(!MovingSearch::usable(last,last));
    auto reverse=last;reverse.utc-=20;reverse.ms-=20000;
    assert(!MovingSearch::usable(reverse,last));

    rolling.reset();last=fixes[begin];
    // Two well-separated epochs also work without any intervening samples.
    unsigned later=begin+8;
    while(later<begin+36 && !MovingSearch::usable(last,fixes[later]))++later;
    assert(later<begin+36);
    auto& next=fixes[later];
    for(auto fix:{last,next}){
        unsigned before=atlas.readBytes;
        rolling.add(fix);atlas.beginFrame();rolling.tick(fix.ms,atlas.rideFiles());end();
        printf("Sparse baseline: +%d s, %u options, %u bytes\n",int(fix.utc-last.utc),rolling.page.total,atlas.readBytes-before);
        assert(bool(rolling.page.n)==(fix.utc==next.utc));
    }
    rolling.reset();
    // An isolated phone position uses its actual course, never a fake
    // preceding position. Test the live card handoff, including a delayed fix.
    for(bool deferred:{false,true}){
        binding::sdOnly=binding::hasFix=true;binding::view=View::Rail;
        binding::cardRide.reset();binding::cardNet.reset();
        NavFix f;f.hasSpeed=f.hasCourse=f.hasPrecision=true;
        f.unixSeconds=next.utc;f.utc=(next.utc%86400)*1000;f.speed=next.kmh/3.6f;
        f.lat=next.lat*1e-5;f.lon=next.lon*1e-5;f.sigma=next.sigmaM;
        auto raw=book.project(f.lon,f.lat);binding::receiverCentre=raw;
        auto r=rideReading(f,next.ms,raw,{},-1);r.fromPhone=true;
        field::V course{(next.lon-last.lon)*cosf(f.lat*.017453293f),float(next.lat-last.lat)};
        r.course=course*(1/field::norm(course));
        auto now=next.ms+(deferred?600000:1200);
        binding::cardObserve(r,false,deferred,now);binding::cardWork(now);
        auto& current=*binding::cardRide;
        assert(!current.manual && !current.visits() && !current.stops.n && current.page.total);
        bool listed=false;
        for(unsigned j=0;j<current.page.n;++j)
            listed|=ridebook::sameRun(current.page.trains[j].key(),target.key());
        printf("Isolated %s fix: %u automatic options, target on first page=%d\n",
               deferred?"cached":"fresh",current.page.total,listed);
        assert(listed);
        binding::cardRide.reset();binding::cardNet.reset();
        binding::sdOnly=binding::awayFromGraph=binding::awayFromTable=false;
    }
}
static void between(){
    // Exercise a directed planet leg. Use the independent, file-backed reader as a source of receiver positions.
    constexpr int stops[][2]={{5252550,1336930}};
    uint32_t now=5000;int64_t start=stamp(10,30);
    for(auto& site:stops){
        auto platform=[&]{
            journey.reset();now=5000;
            for(unsigned i=0;i<9;++i){
                journey.add({site[0],site[1],start+i,now,0,9});
                atlas.beginFrame();journey.tick(now,atlas.rideFiles());end();now+=1000;
            }
        };
        platform();auto& page=journey.page;if(page.table || !page.n)continue;
        auto count=page.n;
        for(unsigned i=0;i<count;++i){
            if(i)platform();
            assert(journey.select(i+2,now) && journey.page.total==1);
            atlas.beginFrame();auto files=atlas.rideFiles();journey.tick(now,files);end();
            auto& t=journey.choice;if(!journey.passage.ready() || t.next.utc-t.departure<120)continue;
            atlas.beginFrame();files=atlas.rideFiles();assert(lookup.begin(files));uint8_t ed[32],id[32],flags;
            assert(lookup.identity(0,ed,id));MapBytes f;assert(files.open(files.ctx,2,files.refs->curves[0],f));
            auto get=[&](uint32_t pg,uint8_t* out){return f.get(pg*4096,out,4096);};
            sd::RouteCard pc;sd::CurveLeg leg;assert(pc.open(get,f.len,ed,id));
            assert(pc.leg(get,t.run,t.match.at.seq,leg,flags)==sd::PathStatus::Ok);
            auto length=leg.lengthCm();int seconds=int(t.next.utc-t.departure);
            if(length<300000 || length>20000000){end();continue;}
            std::vector<sd::ReceiverEpoch> fixes;
            for(int j=0;j<=seconds;++j){
                sd::CurvePosition p;auto d=uint32_t(uint64_t(length)*j/seconds);
                assert(pc.position(get,leg,d,p)==sd::PathStatus::Ok);
                fixes.push_back({int32_t(lround(p.latE6*.1)),int32_t(lround(p.lonE6*.1)),t.departure+j+300,now,
                                 float(length*.036/seconds),9});now+=1000;
            }
            end();auto m=mounts;unsigned supported=0;
            auto& passage=journey.passage;
            auto plan=passage.active().plan();
            for(int j=seconds/3;j<2*seconds/3;++j){
                auto obs=fixes[j];journey.add(obs);atlas.beginFrame();assert(!journey.tick(obs.ms,atlas.rideFiles()));end();
                MapEstimate marker;ridebook::PositionDensity law;
                if(passage.position(marker,law,obs.ms)){
                    assert(marker.train.point.delay==passage.forecast(obs.ms).delay);
                    assert(field::norm(marker.pose.p-RailChart::point(obs.lon,obs.lat))<5);
                    ++supported;
                }
            }
            assert(supported>unsigned(seconds/4) && m==mounts);
            journey.gap();auto last=passage.active().anchor;
            auto far=fixes.back();far.lat+=100000;journey.add(far);
            atlas.beginFrame();journey.tick(far.ms,atlas.rideFiles());end();
            assert(passage.active().anchor.at==last.at && passage.forecast(far.ms).ok && m==mounts);
            printf("Onward: %s %s to %s, %u m, %u measured positions, %u retained calls, no further card reads\n",
                   t.label,t.here.name,t.next.name,length/100,supported,plan.n);
            assert(!strcmp(t.label,"ICE 602"));
            if(atlas.rideFiles().refs->motion[0].bytes)movingStart(fixes,t);
            drive(fixes);
            journey.reset();assert(!journey.passage.ready());return;
        }
    }
    assert(false && "Expected a qualified planet leg");
}
static void connectedWindow(field::V pos){
    static LocalRails graph;
    atlas.beginFrame();auto file=atlas.trackFile();
    assert(graph.load(file,pos,{}));
    // Follow an actual crossing of the initial crop. A missing SD read
    // must keep the original graph and the old receiver edge IDs intact.
    int boundary=-1,incoming=-1;
    graph.nearby(graph.ground(pos),10000,[&](int edge){
        auto e=graph.edge(edge);
        for(int i:{e.a,e.b})if(!graph.loaded(i)){boundary=i;incoming=edge;}
    });
    assert(boundary>=0 && graph.room());
    auto old=graph.edge(incoming);
    assert(!graph.extend({},boundary) && !graph.loaded(boundary));
    assert(graph.extend(file,boundary) && graph.loaded(boundary));
    assert(graph.edge(incoming).a==old.a && graph.edge(incoming).b==old.b);
    unsigned copies=0;
    graph.incident(boundary,[&](int edge){
        auto e=graph.edge(edge);
        copies+=e.a==old.a && e.b==old.b;
    });
    assert(copies==1 && !graph.extend(file,boundary));end();
}
static void local(){
    Network net;auto pos=book.project(-.1411,50.8288);
    connectedWindow(pos);
    net.observe({1,pos,{},9,true,0});atlas.beginFrame();
    assert(net.due(1000) && net.refresh(1000,atlas.trackFile()));end();
    field::Pose snap;assert(net.predict(1,snap));assert(field::norm(snap.p-pos)<55);
    auto m=mounts;
    for(int i=2;i<=30;++i){net.observe({float(i),pos,{},9,true,0});assert(!net.due(i*1000));}
    for(int i=0;i<1000;++i)assert(net.predict(30+i*.04f,snap));
    assert(mounts==m && snap.edge>=0 && field::norm(snap.p-pos)<55);
    printf("Brighton: %.1f m to rail, 1000 predictions with zero SD mounts, graph %zu B, journey %zu B\n",
        field::norm(snap.p-pos),sizeof(net),sizeof(journey));
    // Cross the circular buffer boundary and compare with delivery in
    // order, including a coincident timestamp on a different receiver.
    Network ordered;ordered.observe({1,pos,{},9,true,0});atlas.beginFrame();
    assert(ordered.refresh(1000,atlas.trackFile()));end();
    field::Fix phone{90,pos+snap.d*12,{},4,true,0};
    for(int i=2;i<=91;++i){
        field::Fix local{float(i),pos,{},9,true,0};
        ordered.observe(local);if(i==90)ordered.observe(phone,true);
        if(i>30)net.observe(local);
    }
    field::Component before,actual,reference;
    assert(net.component(91,0,before));
    net.observe(phone,true);
    assert(net.component(91,0,actual) && ordered.component(91,0,reference));
    assert(actual.xx==reference.xx && actual.xx!=before.xx);
    assert(ordered.observedStand()>80 && ordered.observedStand()==net.observedStand());
    auto seen=net.observedStand();
    net.departureNoise(ridebook::departureTrial());
    field::Pose later;
    assert(net.predict(101,later) && net.predict(121,later) && net.observedStand()==seen);
    assert(field::norm(actual.mean.p-reference.mean.p)<.01f && actual.age==0);
    // A ten-minute-old cached observation predates boot and the first
    // checkpoint. Preserve the newer track state and its time base.
    net.observe({-509,pos,{},300,true,0},true);
    assert(net.component(91,0,actual) && actual.age==0 && actual.xx==reference.xx);
    assert(field::norm(actual.mean.p-reference.mean.p)<.01f);
    assert(net.observedStand()==seen);
    ordered.observe({97,pos,{},55,false,-1},true,0,true);
    assert(ordered.observedStand()==seen);
    ordered.reset();assert(ordered.observedStand()==0);
    Network cold;
    cold.observe({-590,pos,{},12,true,0},true);
    atlas.beginFrame();assert(cold.refresh(10000,atlas.trackFile()));end();
    assert(cold.component(10,0,actual) && actual.age==600);
    cold.observe({11,pos,{},9,true,0});
    assert(cold.component(11,0,actual) && actual.age==0);
    net.observe({100,book.project(-3.1883,55.952),{},9,true,0});assert(net.due(100000) && !net.predict(100,snap));
    atlas.beginFrame();assert(net.refresh(100000,atlas.trackFile()));end();
    assert(net.predict(100,snap) && field::norm(snap.p-book.project(-3.1883,55.952))<55);
}
static void cache(){
    FatCache fat;unsigned reads=0;uint8_t b[512];auto get=[&](unsigned at){assert(fat.get(at,1,b,[&](){memset(b,++reads,512);return true;}));return b[0];};
    fat.mount(32,3000);assert(get(32)==1 && get(32)==1 && get(31)==2 && get(31)==3 && get(288)==4 && get(32)==5);
    fat.mount(32,3000);assert(get(32)==6);assert(!fat.get(33,1,b,[](){return false;}) && get(33)==7);
    AtlasCache c;ObjectRef r{60002,"key"};std::vector<uint8_t> mem(60002,13);
    assert(c.get(r,0,mem.data(),60002,[](){return true;}));mem[59999]=0;
    assert(c.get(r,0,mem.data(),60002,[](){return false;}) && mem[59999]==13);
    r.hash[2]='z';assert(!c.get(r,0,mem.data(),60002,[](){return false;}));
    assert(!c.get(r,1,mem.data(),60002,[](){return true;}));
}
static void zoomPages(){
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    auto all=atlas.bounds.overview();
    assert(all.scale>8000 && all.scale<atlas.bounds.maxScale());
    assert(all.ux==0 && all.uy==1);
    auto checkCorners=[&](Page page){
        assert(page.scale<=atlas.bounds.maxScale()+.01f);
        for(float x:{atlas.bounds.west,atlas.bounds.east})for(float y:{atlas.bounds.south,atlas.bounds.north}){
            auto uv=page.pixel({x,y});
            assert(uv.x>=12 && uv.x<=528 && uv.y>=34 && uv.y<MapRows-TripRows);
        }
    };
    checkCorners(all);
    field::Pose pose{{},{1,0},24,0,field::Tracked};
    auto east=atlas.bounds.overview(pose);
    assert(east.ux==1 && east.uy==0 && east.scale<all.scale);
    pose.d={.99f,.1f};
    assert(atlas.bounds.overview(pose,&east).uy==0);
    pose.v=0;
    assert(atlas.bounds.overview(pose,&east).uy==1);
    pose.v=30;pose.state=field::Stale;
    assert(atlas.bounds.overview(pose,&east).uy==1);
    pose.state=field::Coasting;
    for(int i=0;i<360;++i){
        float a=i*.01745329252f;
        pose.d={sinf(a),cosf(a)};
        auto p=atlas.bounds.overview(pose);
        checkCorners(p);assert(field::dot(pose.d,{p.ux,p.uy})>.999f);
    }
    // Resolve the test input independently of the renderer's choice of rail layer.
    Part wide{};
    for(const char* name:{"/FIELDATLAS/edition0.json","/FIELDATLAS/edition1.json"}){
        std::ifstream f(root+name);if(!f)continue;
        std::string body{std::istreambuf_iterator<char>(f),{}};
        TerrainRef ref;
        if(terrainRef(body.data(),body.size(),atlas.rideFiles().verify,ref) && !strcmp(ref.digest,atlas.timetableId()))
            wide=quickLayer("RLS1",ref.track);
    }
    assert(!quickLayer("RLS1",atlas.rideFiles().refs->times[0]).len);
    for(float scale:{all.scale,atlas.bounds.maxScale(),east.scale,5600.f,4199.f,2800.f,1400.f,1399.f,851.f}){
        Page page=all;page.scale=scale;
        if(scale!=all.scale){page.ux=.6f;page.uy=.8f;}
        if(scale==atlas.bounds.maxScale()){page.ux=0;page.uy=1;}
        if(scale==east.scale)page=east;
        atlas.beginFrame();auto stats=atlas.draw(dem,ink,page,false);end();
        assert(stats.lines);
        if(quickAtlas.len && scale>=all.scale)assert(stats.water && stats.names);
        printf("Wide %.1f m/px: %u patches, %u names, %u coast edges\n",scale,stats.lines,stats.names,stats.water);
        preview::save(fb.data(),output,"europe-"+std::to_string(int(scale)));
        if(wide.len && scale>=CardTracks::RegionalAt){
            CardTracks pen;ink.clear();
            auto noCard=[](uint32_t,uint8_t*){assert(false);return false;};
            assert(pen.draw(ink,page,0,noCard,true,wide)==stats.lines);
            assert(pen.level==(scale>=CardTracks::MainAt?5:4) && !pen.pages && pen.strokes()==stats.lines);
            printf("Wide rail %.1f: %08x\n",scale,pen.checksum());
            auto before=fb;auto truncated=wide;truncated.len=4;
            assert(!pen.draw(ink,page,0,noCard,true,truncated) && before==fb && !pen.strokes());
        }
    }
    for(unsigned i=0;i<6;++i){
        Page p{};assert(binding::previewZoom(p,i));atlas.beginFrame();auto stats=atlas.draw(dem,ink,p,true);end();
        assert(stats.lines && stats.names);preview::save(fb.data(),output,"zoom-"+std::to_string(i));
        ScrollSheet sheet;sheet.capture(fb.data(),p,MapRows,true);Page q=p;q.scale*=.5f;
        auto starts=mounts;ink.clear();assert(atlas.preview(sheet,ink,q,MapRows) && mounts==starts);
        // Expand each occupied source cell by one cell. The skip must be
        // bit-exact for both rotations and crops, including partial columns.
        std::vector<uint8_t> sparse(field::Plane,0),a(field::Plane),b(field::Plane);
        for(unsigned j=0;j<sparse.size();j+=37+i*7)sparse[j]=1<<(j%8);
        GroundIndex grid;grid.build(sparse.data());assert(grid.sparse());
        for(float ratio:{.35f,.7f,1.f,1.14f,1.75f})for(float angle:{-1.6f,-.41f,.75f,2.7f}){
            auto r=p;r.scale*=ratio;r.x+=int(24*p.scale);r.ux=cosf(angle);r.uy=sinf(angle);
            std::fill(a.begin(),a.end(),0xa5);b=a;
            assert(sheet.transform(a.data(),r,MapRows-TripRows,sparse.data()));
            assert(sheet.transform(b.data(),r,MapRows-TripRows,sparse.data(),&grid));
            assert(a==b);
        }
        preview::save(fb.data(),output,"pinch-"+std::to_string(i));
        // Last sample in the USB motion trial. Check the same composition on the S3.
        q=p;q.x+=int(15*p.scale*4);q.scale*=1-.025f*14;
        float turn=.03f*15;q.ux=p.ux*cosf(turn)-p.uy*sinf(turn);q.uy=p.uy*cosf(turn)+p.ux*sinf(turn);
        ink.clear();assert(atlas.preview(sheet,ink,q,MapRows) && mounts==starts);
        printf("Twist %u: %08x\n",i,mapCrc(fb.data(),fb.size()));
        preview::save(fb.data(),output,"twist-"+std::to_string(i));free(sheet.saved);
        atlas.beginFrame();auto track=atlas.trackFile();CardTracks pen;ink.clear();
        auto readPage=[&](uint32_t pg,uint8_t* out){return track.get(4096*pg,out,4096);};
        assert(pen.draw(ink,p,track.len,readPage));end();
        printf("Zoom %u: %08x\n",i,pen.checksum());
    }
}
static void positionEvidence(){
    using namespace ridebook;
    RunKey k{123,20261214};
    PositionDensity d;
    d.add(k,0,0,.5f,true);d.add(k,500,0,.5f,true,true);
    auto posterior=[&](float radius,float power=1.f){
        RideSession s;s.pin(k);
        PositionFactor f(PositionNoise::android(radius),power);
        // Both candidate platforms have finite likelihood. The measurement
        // is 300 m off the first, further still from the second.
        assert(f.evaluate(d,k,[](float x){return 90000.f+x*x;}));
        auto gain=f.apply(s,123,5000);
        assert(fabsf(gain-f.marginal)<1.e-5f && s.joint.at==5000);
        return s.joint.find(k)->probability(true);
    };
    float narrow=posterior(60),wide=posterior(300),flat=posterior(1.e7f);
    assert(narrow>0 && narrow<wide && wide<.5f && fabsf(flat-.5f)<.00001f);
    assert(fabsf(posterior(60.2f)-narrow)<.001f);
    assert(posterior(300,.25f)>wide);
    // Two phases can have identical position likelihoods. Doppler still
    // separates them, even with no useful horizontal precision.
    auto motion=[&](float v,float variance,float weight){
        CellSpeeds speeds;
        for(int i=0;i<MotionLaw::Cells;++i)speeds.put(1,i,20,20,variance);
        PositionNoise noise;noise.speedPower=weight;
        PositionFactor f(1500,1,noise);
        RideSession s;s.pin(k);
        assert(f.evaluate(d,k,[](float){return 90000.f;},&speeds,v));
        assert(fabsf(f.apply(s,123,5000)-f.marginal)<1.e-5f);
        return s.joint.find(k)->probability(true);
    };
    float fast=motion(20,0,1);
    assert(fast>.95f && motion(0,0,1)<.05f && motion(NAN,0,1)==.5f);
    assert(motion(20,0,0)==.5f && motion(20,0,.25f)<fast && motion(20,100,1)<fast);
    // Reverse projected cells map back to their original motion indices.
    d.clear();float x[MotionLaw::Cells+1];
    for(int i=0;i<=MotionLaw::Cells;++i)x[i]=-100*MotionLaw::z(i);
    d.project(k,x,{},1,-1,false,false);
    RideSession s;s.pin(k);
    PositionFactor f(150);
    assert(f.evaluate(d,k,[](float a){return (a+200)*(a+200);}));
    assert(fabsf(f.apply(s,321,8000)-f.marginal)<.00001f);
    assert(s.joint.find(k)->law(0).median()>0);
    d.partial=true;
    assert(!f.evaluate(d,k,[](float){return 1.f;}));
}
// Compare independent searches with the same observations in measurement
// order. Only the scorer knows the public service label. Count the first
// occurrence, including when a second table describes the same train.
static int recordedSearches(const char* label){
    std::vector<sd::ReceiverEpoch> samples;
    int64_t stamp;int lat,lon;float kmh,accuracy,degrees;
    while(std::cin>>stamp>>lat>>lon>>kmh>>accuracy>>degrees){
        if(!samples.empty() && stamp/30000<=samples.back().stamp()/30000)continue;
        float angle=degrees*.017453293f;
        sd::ReceiverEpoch r{lat,lon,stamp/1000,uint32_t(stamp),kmh,ridebook::PositionNoise::android(accuracy),
                            true,uint16_t(stamp%1000),false,sinf(angle),cosf(angle)};
        if(MovingSearch::directed(r))samples.push_back(r);
    }
    if(!std::cin.eof() || samples.empty()){
        fputs("Check the input and the time range for moving fixes.\n",stderr);return 1;
    }
    atlas.beginFrame();assert(atlas.open(dem));end();
    static MovingSearch index;
    auto evaluate=[&](const char* name,int step,bool history){
        static CardJourney tracked;
        unsigned n=0,first=0,pair=0,firstPage=0,listed=0,empty=0,displayed=0;
        for(int shift=0;shift<std::max(1,step);shift+=30){
            index.reset();tracked.reset();int64_t next=samples.front().utc+shift;
            for(const auto& r:samples){
                if(r.utc<next)continue;
                next=r.utc+step;++n;
                if(!history)index.reset();
                atlas.beginFrame();auto files=atlas.rideFiles();
                assert(lookup.begin(files));
                if(index.find(lookup,files,r,nullptr)){
                    TrainPage page;unsigned at=0,rank=0;
                    do{
                        assert(index.page(lookup,at,page,!at));
                        for(unsigned j=0;j<page.n && !rank;++j)
                            if(!strcmp(page.trains[j].label,label))rank=at+j+1;
                        at+=page.n;
                    }while(!rank && page.more());
                    if(rank){++listed;first+=rank==1;pair+=rank<=2;firstPage+=rank<=TrainPage::Limit;}
                }else ++empty;
                end();
                if(history){
                    // Score the active route choice separately from the index.
                    tracked.add(r);atlas.beginFrame();tracked.tick(r.ms,atlas.rideFiles());end();
                    if(tracked.page.n && !strcmp(tracked.choice.label,label))++displayed;
                }
            }
        }
        printf("%s: %u searches, %u first, %u top two, %u first page, %u listed, %u empty\n",
               name,n,first,pair,firstPage,listed,empty);
        if(history)printf("Active service: %u of %u\n",displayed,n);
    };
    evaluate("Isolated moving fixes",0,false);
    evaluate("Ten-minute samples, independent",600,false);
    evaluate("Ten-minute samples, with history",600,true);
    return 0;
}
#include "rail_range_replay.h"
#include "mobility_replay.h"
#include "velocity_course.h"
#include "darwin_trial.h"
#include "assist_timing.h"
#include "recorded_replay.h"
#include "blackout_replay.h"
#include "route_bank.h"
#include "rest_replay.h"
int main(int argc,char** argv){
    range_replay::checkSupport();
    assert(std::abs(range_replay::disk(1.509592,0)-.68)<1e-5);
    assert(range_replay::disk(1,1)<range_replay::disk(1,0));
    positionEvidence();forecastCamera();
    RouteOdds odds;odds.start(.6f);
    odds.updateLogOdds(-60);
    assert(odds.primary()>0 && odds.primary()<1e-20f);
    odds.updateLogOdds(60);assert(fabsf(odds.primary()-.6f)<.00001f);
    for(int i=1;i<=180;++i)odds.observe(i,18,4,9);
    assert(fabsf(odds.primary()-.6f)<.0001f);
    odds.observe(181,750,7,9);assert(odds.primary()<.1f);auto w=odds.primary();
    odds.observe(181,0,750,8);odds.observe(182,NAN,0,8);odds.observe(1200,12,16,8);
    assert(odds.primary()==w);
    odds.observe(1210,8,750,8);odds.observe(1216,6,750,8);assert(odds.primary()>.9f);
    odds.start(.6f);odds.updateLogOdds(-200);
    odds.segment(600,{});assert(odds.primary()>0 && odds.primary()<.01f);
    odds.updateLogOdds(15);assert(odds.primary()>.99f);
    assert(argc>=4 && argc<=8);root=argv[1];output=argv[2];assert(book.beginUI());
    std::vector<uint8_t> fast;
    if(argc>=5 && *argv[4]){fast=data(argv[4]);quickAtlas={fast.data(),fast.size()};}
#ifdef H752_READ_TRACE
    if(argc==6 && !strcmp(argv[5],"--hours-trace")){
        atlas.beginFrame();assert(atlas.open(dem));end();
        unsigned savings=0;
        for(int seconds:{-300,-1,0,1,5399,5400,5401,21600,43200,64800,86399,86400,1797520095%86400}){
            std::vector<float> original;
            uint32_t keys=0,total=0,bytes=0;
            for(unsigned pass=0;pass<3;++pass){
                MovingSearch::indexed=pass>0;
                MotionHours::enabled=pass>1;MotionHours::skipped=0;
                atlas.invalidate();journey.reset();journey.bind(atlas.timetableId());journey.passage.serviceBudget(6);
                float course=195*.017453293f;
                sd::ReceiverEpoch fix{5146000,-17300,1797520095/86400*86400+seconds,60000,85,40,true,0,false,sinf(course),cosf(course)};
                journey.add(fix);
                auto before=atlas.readBytes;
                atlas.beginFrame();bool ok=journey.tick(fix.ms,atlas.rideFiles());end();
                std::vector<float> values{float(ok),float(journey.error),float(journey.passage.branches())};
                for(unsigned dt:{3000u,3100u,4500u}){
                    MapEstimate marker;ridebook::PositionDensity law;
                    if(!journey.passage.position(marker,law,fix.ms+dt,nullptr,false)){values.push_back(-1);continue;}
                    values.insert(values.end(),{float(law.n),marker.pose.p.x,marker.pose.p.y,marker.train.meanSpeed});
                    for(unsigned k=0;k<law.n;++k){
                        auto& p=law.paths[k];values.push_back(p.mass);
                        for(int j=0;j<=law.N;++j){values.push_back(p.x[j]);values.push_back(p.law.at(j));}
                    }
                }
                if(!pass){
                    original=values;keys=journey.candidateHash();total=journey.page.total;bytes=atlas.readBytes-before;
                }else{
                    assert(total==journey.page.total && keys==journey.candidateHash());
                    assert(original.size()==values.size() && !memcmp(original.data(),values.data(),values.size()*sizeof(float)));
                    unsigned used=atlas.readBytes-before;
                    if(pass==1){assert(bytes==used);continue;}
                    printf("Hours %d %u %u %u %u %08x %zu\n",seconds,bytes,used,MotionHours::skipped,total,keys,values.size());
                    if(used<bytes)++savings;
                }
            }
        }
        assert(savings);return 0;
    }
    if(argc==6 && !strcmp(argv[5],"--cache-trace")){
        atlas.beginFrame();assert(atlas.open(dem));end();
        printf("Sizes %zu %zu %zu\n",sizeof(Network),sizeof(CardJourney),CardPassage::extraBytes());
        AtlasCache::look=[](const ObjectRef& ref,uint32_t at,unsigned n){printf("Read %.12s %u %u\n",ref.hash,at,n);};
        for(unsigned limit:{2u,6u}){
            atlas.invalidate();
            for(unsigned pass=0;pass<3;++pass){
                journey.reset();journey.bind(atlas.timetableId());journey.passage.serviceBudget(limit);
                float course=195*.017453293f;
                sd::ReceiverEpoch fix{5146000,-17300,1797520095,60000,85,40,true,0,false,sinf(course),cosf(course)};
                if(pass==2){fix.ms+=8000;fix.utc+=8;fix.lat-=164;fix.lon-=70;}
                journey.add(fix);
                auto before=atlas.readBytes;
                printf("Query %u %u\n",limit,pass);
                atlas.beginFrame();assert(journey.tick(fix.ms,atlas.rideFiles()));end();
                printf("Done %u %u %u\n",unsigned(atlas.readBytes-before),journey.page.total,journey.passage.branches());
            }
        }
        return 0;
    }
#endif
    using assist_timing::Campaign;
    if(argc>=6 && !strcmp(argv[5],"--field-reference")){
        if(argc==7)return recorded_replay::run(argv[6],false,false,false,nullptr,nullptr,false,Campaign::Reference);
        return argc==6?assist_timing::run(Campaign::Reference):2;
    }
    if(argc==7 && !strcmp(argv[5],"--graph-quality"))return range_replay::graph(argv[6],true,true);
    if(argc==7 && !strcmp(argv[5],"--graph-motion") && (rail_limits::variant==0 || rail_limits::variant==2))
        return range_replay::graph(argv[6],true);
    if(rail_limits::variant)return 2;
    if(argc==6 && !strcmp(argv[5],"--field-platforms"))return assist_timing::run(Campaign::Platforms);
    if(argc==6 && !strcmp(argv[5],"--field-activity"))return assist_timing::run(Campaign::Activity);
    if(argc==6 && !strcmp(argv[5],"--field-clocks"))return assist_timing::run(Campaign::Clocks);
    if(argc>=6 && !strcmp(argv[5],"--field-regimes")){
        if(argc==7)return recorded_replay::run(argv[6],false,false,false,nullptr,nullptr,false,Campaign::Regimes);
        return argc==6?assist_timing::run(Campaign::Regimes):2;
    }
    if(argc>=7 && !strcmp(argv[5],"--field-gaps")){
        timing_trial::load(argv[6]);
        if(argc==8)return recorded_replay::run(argv[7],false,false,false,nullptr,nullptr,false,Campaign::Gaps);
        return assist_timing::run(Campaign::Gaps);
    }
    if(argc==6 && !strcmp(argv[5],"--field-bank"))return assist_timing::run(Campaign::Bank);
    if(argc>=7 && !strcmp(argv[5],"--field-replay"))
        return recorded_replay::run(argv[6],false,false,false,nullptr,nullptr,false,Campaign::FieldReplay,
                                    argc==8?argv[7]:nullptr);
    if(argc==8){
        if(!strcmp(argv[5],"--wide-trace"))return recorded_replay::run(argv[7],false,false,false,nullptr,argv[6],true);
        if(!strcmp(argv[5],"--route-trace"))return recorded_replay::run(argv[7],false,false,false,nullptr,argv[6]);
        if(!strcmp(argv[5],"--pair-replay"))return recorded_replay::run(argv[7],false,false,false,argv[6]);
        assert(!strcmp(argv[5],"--darwin-recorded"));
        timing_trial::load(argv[6]);return recorded_replay::run(argv[7],false,true);
    }
    if(argc==7 && !strcmp(argv[5],"--darwin-gaps")){
        timing_trial::load(argv[6]);return blackout_replay::run(true);
    }
    if(argc==7 && !strcmp(argv[5],"--pair-bank"))return route_bank::run(atoi(argv[6]),true);
    if(argc==7 && !strcmp(argv[5],"--route-bank"))return route_bank::run(atoi(argv[6]));
    if(argc==7 && !strcmp(argv[5],"--route-budget"))return route_bank::run(atoi(argv[6]),false,true);
    if(argc==7 && !strcmp(argv[5],"--discovery"))return recorded_replay::run(argv[6],false,false,true);
    if(argc==7 && !strcmp(argv[5],"--recorded"))return recorded_replay::run(argv[6]);
    if(argc==7 && !strcmp(argv[5],"--recorded-vectors"))return recorded_replay::run(argv[6],true);
    if(argc>=6 && (!strcmp(argv[5],"--shared-pace") || !strcmp(argv[5],"--disruption"))){
        auto mode=!strcmp(argv[5],"--shared-pace")?Campaign::Pace:Campaign::Disruption;
        if(argc==6)return assist_timing::run(mode);
        if(argc==7)return recorded_replay::run(argv[6],false,false,false,nullptr,nullptr,false,mode);
    }
    if(argc==6 && !strcmp(argv[5],"--assist-plan"))return assist_timing::run(Campaign::Plan);
    if(argc==6 && !strcmp(argv[5],"--assist-field"))return assist_timing::run(Campaign::Field);
    if(argc==7 && !strcmp(argv[5],"--clock-power"))return recorded_replay::run(argv[6],false,false,false,nullptr,nullptr,true);
    if(argc==7 && !strcmp(argv[5],"--graph-ranges"))return range_replay::graph(argv[6]);
    if(argc==7)return range_replay::compare(argv[5],argv[6]);
    if(argc==6 && !strcmp(argv[5],"--live-bank"))return assist_timing::run(Campaign::Wide);
    if(argc==6 && !strcmp(argv[5],"--clock-power"))return assist_timing::run(Campaign::Power);
    if(argc==6 && !strcmp(argv[5],"--assist-timing"))return assist_timing::run();
    if(argc==6 && !strcmp(argv[5],"--blackouts"))return blackout_replay::run();
    if(argc==6 && !strcmp(argv[5],"--mobility"))return mobility_replay::compare();
    if(argc==6 && !strcmp(argv[5],"--rest"))return rest_replay::run();
    if(argc==6 && !strcmp(argv[5],"--rest-departures"))return rest_replay::run(true);
    rest_replay::check();
    velocity_trial::check();
    if(argc==6)return recordedSearches(argv[5]);
    assert(!book.diagnostic("PATH").len && !book.diagnostic("SCHD").len && !book.diagnostic("YEAR").len);
    cache();
#ifdef H752_SD_FAST
    paintedMaps();
#endif
    terrain();
    // A timetable refresh between two draws used to evict nearly the whole map.
    Page preview{};
    assert(binding::previewAtlas(preview));
    const auto warm=mounts;
    terrain();
    assert(binding::previewAtlas(preview) && mounts==warm);
    if(!strcmp(atlas.rideFiles().refs->times[0].hash,
               "39adfcd75f037db895857dc6eee0b1263a1e56765387c5995831797da5083d9c"))feed=december;
    maps("glenfinnan",56.8724,-5.4319);maps("brighton",50.8288,-.1411);local();live(argv[3]);between();stations();supplements();platforms();railZoom();zoomPages();
    absent=true;atlas.beginFrame();assert(atlas.open(dem));
    assert(!lookup.begin(atlas.rideFiles()) || lookup.near({5153100,-12600,stamp(12,5,feed.ukDay)})==sd::Status::Invalid);
    end();assert(!atlas.known && !atlas.timetableId());
    puts("SD reader replay passed");
}
