// SPDX-License-Identifier: GPL-3.0-only
// Replay the application SD reader on a prepared edition. FatFs and SPI are the host boundary.
#include "../firmware/atlas_pro/src/card_terrain.h"
#include "portrait_preview.h"
#include <cassert>
#include <ctime>
#include <fstream>
#include <vector>
using namespace badge;
using namespace badge::card;
static TerrainCard atlas;
static Terrain dem;
static Book book;
static SwissGraph graph;
static RideLookup lookup;
static std::string output;
static int64_t stamp(int hour,int minute,int day=10,int month=12,int year=2026){
    tm t{};t.tm_hour=hour;t.tm_min=minute;t.tm_mday=day;t.tm_mon=month-1;t.tm_year=year-1900;return timegm(&t);
}
static void end(){atlas.finish(dem);assert(!SPI.active && !opens && mounts==atlas.starts);}
static std::vector<uint8_t> data(const std::string& path){std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
static void maps(const char* label,double lat,double lon){
    auto centre=book.project(lon,lat);Page p{int32_t(centre.x),int32_t(centre.y),3,0,1,0,0,0,0};
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;i++)ink.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    auto paint=[&](){
        atlas.beginFrame();assert(atlas.open(dem));
        auto stats=drawSwiss(graph,ink,p,false,false,&dem,nullptr,nullptr,{},
            [](CardInk& c,const Page& q){return atlas.paintRails(c,q);},[](const Page& q){return atlas.scenery(q);});
        end();assert(stats.tiles && stats.names && stats.lines);
    };
    auto bytes=atlas.readBytes;paint();auto cold=atlas.readBytes-bytes;auto first=fb;
    auto starts=mounts;bytes=atlas.readBytes;
    paint();assert(first==fb && mounts==starts && bytes==atlas.readBytes);
    p.y+=300;paint();unsigned nearby=atlas.readBytes-bytes;
    p.y-=300;paint();assert(first==fb);
    preview::save(fb.data(),output,label);
    printf("%s: %u cold bytes, 0 warm, %u at +300 m, %u further sessions\n",label,cold,nearby,mounts-starts);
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
    query({{4583210,903180,stamp(10,13,13),E::Arrival},{4580900,907230,stamp(10,21,13),E::Arrival}},1,"Chiasso - Como");
    assert(!strcmp(pick.label,"S10 25117") && pick.minutes()==7 && !strcmp(pick.next.name,"Como Camerlata"));
    assert(pick.next.utc>stamp(10,14,13) && pick.next.utc<stamp(10,30,13));
    query({{5577434,-201097,stamp(11,32),E::Arrival},{5595200,-318830,stamp(12,19),E::Arrival}},1,"East Coast");
    assert(!strcmp(pick.label,"XC1020") && !pick.next.utc);
    query({{5418866,-636253,stamp(10,59),E::Arrival},{5400114,-641252,stamp(11,19),E::Arrival},{5371200,-633550,stamp(11,43),E::Arrival}},2,"Enterprise");
    assert(pick.minutes()==7 && !strncmp(pick.next.name,"Dublin Connolly",15));
    query({{5153100,-12600,stamp(12,5),E::Present}},30,"London");
    assert(page.n==12 && page.more());auto after=page.trains[11].match;auto first=pick.match.at.key;
    atlas.beginFrame();assert(lookup.begin(atlas.rideFiles()));
    assert(lookup.find(ride,page,pick,manual,0,&after) && page.skipped==12 && page.n==12);
    assert(sd::same(first,pick.match.at.key));pick=page.trains[5];manual=true;auto wanted=pick.match.at.key;
    assert(lookup.find(ride,page,pick,manual,0) && manual && sd::same(wanted,pick.match.at.key));end();
    manual=false;
    query({{5395830,-109300,stamp(12,0,2,2,2031),E::Present}},0,"York");
    assert(page.table==1 && pick.usual());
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
int main(int argc,char** argv){
    assert(argc==4);root=argv[1];output=argv[2];auto swiss=data(std::string(argv[3])+"/swiss.bin");
    assert(book.begin() && graph.begin(swiss.data(),swiss.size()));cache();
    maps("glenfinnan",56.8724,-5.4319);maps("brighton",50.8288,-.1411);stations();
    absent=true;atlas.beginFrame();assert(atlas.open(dem));
    assert(!lookup.begin(atlas.rideFiles()) || lookup.near({5153100,-12600,stamp(12,5)})==sd::Status::Invalid);
    end();assert(!atlas.known && !atlas.timetableId());
    puts("SD reader replay passed");
}
