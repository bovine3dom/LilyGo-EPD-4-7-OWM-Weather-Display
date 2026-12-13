// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/junction_picker.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
using namespace badge;using namespace ridebook;
static std::vector<uint8_t> bytes(const char* p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
    assert(argc==3);auto blob=bytes(argv[1]),pilot=bytes(argv[2]);FieldTrips f;Book b;PickerEnds ends;
    assert(f.begin(blob.data(),blob.size()) && b.begin());auto part=b.serviceEnds();assert(ends.open(part.p,part.len));
    auto line=[&](const char* title){for(int i=0;i<int(f.count());++i)if(!strcmp(f.title(i),title))return i;return -2;};
    const int base=line("Gotthard base"),mountain=line("Gotthard mountain"),locarno=line("Locarno");assert(base>=0 && mountain>=0 && locarno>=0);
    Timetable tt;assert(f.open(base,tt,nullptr,0));RunKey ic;for(int i=0;*tt.label(i);++i)if(!strcmp(tt.label(i),"IC21 684") && tt.plan({i,20261211}).n)ic={i,20261211};
    assert(ic.run>=0);auto plan=tt.plan(ic);const auto platform=plan.stop(0);assert(!strcmp(tt.name(platform.id),"Bellinzona"));
    auto departed=uint32_t(plan.dep(0));int dir=plan.stop(1).chain>platform.chain?1:-1;auto shared=f.pose(base,platform.chain+1500*dir,dir,25,field::Tracked);
    assert(f.on(mountain,shared.p,shared.d,25,0).line==mountain);
    JunctionLog log;JunctionPicker menu;RideSession s;unsigned sheet=0;
    auto search=[&](uint32_t now,bool first=true){menu.update(f,b,pilot.data(),pilot.size(),ends,log,tt,s,now,sheet,first);assert(menu.complete);};
    auto count=[&](const char* name){int n=0;for(unsigned j=0;j<menu.list.total;++j)n+=!strcmp(menu.row(j)->name,name);return n;};
    auto north=[&](unsigned m,uint32_t utc,uint32_t tick){auto pose=f.pose(base,platform.chain+int(m)*dir,dir,25,field::Tracked);
        log.add({utc,tick,pose.p,pose.d,90,7});};
    assert(f.open(mountain,tt,nullptr,0));auto here=f.on(mountain,shared.p,shared.d,25,0);
    auto only=tt.match({},{},{departed+75,here.loc.s,here.loc.dir});
    for(auto& k:only.items)assert(k.key.run<0 || strcmp(tt.label(k.key.run),"IC21 684"));
    auto meterAt=s.meter.elapsed_ms;auto observed=s.meter.visit_count;
    north(500,departed+30,1000);north(1500,departed+75,46000);search(46000);
    std::cout<<"Shared track ("<<menu.sections<<" sections, "<<menu.list.total<<" distinct services):";
    for(unsigned i=0;i<menu.list.total;++i)std::cout<<' '<<menu.row(i)->name;
    std::cout<<'\n';
    assert(menu.sections>=2 && count("IC21 684")==1 && count("S10 25774")==1 && f.active()==mountain);
    unsigned match=0;while(strcmp(menu.row(match)->name,"IC21 684"))++match;auto choice=*menu.row(match);
    assert(choice.train.line==base && !strcmp(choice.route.to.name,"Basel SBB") && choice.route.to.seconds==18*3600+55*60);
    assert(menu.ink({int(match),20261211}).title==menu.row(match)->name);
    // The chooser uses the same observed UTC through an entire bore. A selection does not add a station visit.
    unsigned before=menu.list.total;search(30*60000+46000);assert(menu.list.total==before && !menu.fresh && count("IC21 684")==1);
    auto newRide=log;newRide.split(47000);assert(!newRide.last.utc);
    sheet=menu.offset()+match;NamedTrain chosen;
    assert(menu.select(sheet,[&](NamedTrain k){chosen=k;return true;}) && sameTrain(chosen,choice.train));
    FieldTrips::Table target;assert(f.inspect(chosen.line,target,nullptr,0));auto q=JunctionPicker::query(f,b,log,chosen.line,target.tt,s,30*60000+46000);
    assert(q.p.utc==departed+75 && q.trail.n==1 && q.trail.points[0].utc==departed+30 && target.tt.match(q.events,q.trail,q.p,{}, {},chosen.key).includes);
    assert(f.active()==mountain && s.meter.elapsed_ms==meterAt && s.meter.visit_count==observed && !s.events.n);
    // A rider choice also applies to the multi-section picker without GPS.
    assert(f.open(base,tt,nullptr,0));s.pin(ic);
    search(46000);assert(menu.list.total==1 && menu.sections==1 && count("IC21 684")==1);
    assert(menu.pinned.run==0 && menu.list.service.candidates==1);
    auto saved=log;log={};search(90000);
    assert(menu.list.total==1 && count("IC21 684")==1);
    StationPlaces aliases;
    assert(!followSection(f,tt,s,aliases,mountain,{departed+75,here.loc.s,here.loc.dir},nullptr,0));
    assert(f.active()==base && sameRun(s.selected,ic) && !strcmp(tt.label(s.selected.run),"IC21 684"));
    sheet=1;
    assert(menu.select(sheet,[&](NamedTrain k){return k.key.run<0 && s.useTrain(tt,k.key,90000);}));
    log=saved;search(90000);assert(menu.list.total>1 && s.selected.run<0);
    // At the interchange after a split, the incoming local table also offers the outgoing IC. Keep its onward leg.
    log={};log.add({departed,1000,{platform.east,platform.north},{},0,7,platform.id});assert(f.open(locarno,tt,nullptr,0));log.split(8000);assert(log.n==1 && log.last.utc==departed);search(8000);
    std::cout<<"Interchange: "<<menu.sections<<" sections, IC21 684 x"<<count("IC21 684")<<'\n';
    assert(menu.sections>=3 && count("IC21 684")==1);for(unsigned i=0;i<menu.list.total;++i)if(!strcmp(menu.row(i)->name,"IC21 684"))assert(menu.row(i)->train.line==base);
    auto oldSite=log;oldSite.split(130000);assert(!oldSite.last.utc);
    assert(f.open(mountain,tt,nullptr,0));Anchor summit{};for(unsigned i=0;i<tt.stations;++i)if(!strcmp(tt.name(tt.anchors[i].id),"Airolo"))summit=tt.anchors[i];
    assert(summit.id);log.add({departed+3000,3001000,{summit.east,summit.north},{},0,7,summit.id});search(3001000);
    assert(menu.available && count("IC21 684")==0); // a new observation beyond the fork excludes the base route
    // An independent junction: start in the Basel table at Olten. Services in at least two other
    // tables must survive, and paging must reach each one, even when their local run indices collide.
    int a=line("Hauenstein");assert(f.open(a,tt,nullptr,0));Anchor station{};for(unsigned i=0;i<tt.stations;++i)if(!strcmp(tt.name(tt.anchors[i].id),"Olten"))station=tt.anchors[i];
    assert(station.id);log={};log.add({departed+3600,1000,{station.east,station.north},{},0,7,station.id});search(1000);assert(menu.sections>=3 && menu.list.total>TrainList::Limit);
    bool represented[128]{};unsigned seen=0;do{
        for(unsigned j=0;j<menu.list.n;++j){sheet=j+menu.offset();bool ok=menu.select(sheet,[&](NamedTrain k){represented[k.line+1]=true;return sameTrain(k,menu.row(seen)->train);});assert(ok);++seen;}
        if(!menu.list.more())break;
        sheet=menu.offset()+menu.list.n;assert(!menu.select(sheet,[](NamedTrain){return false;}));
    }while(true);
    assert(seen==menu.list.total && std::count(represented,represented+128,true)>=3);
    std::cout<<"Olten: "<<seen<<" dated services across "<<menu.sections<<" timetable sections.\n";
    log={};search(3000);assert(!menu.list.total && !menu.available);
    // One observed platform and its original time suffice, even with the inbound table still active.
    const int berg=line("Engelberg"),rigi=line("Rigi");assert(berg>=0 && rigi>=0);
    for(bool outbound:{true,false}){
        const char* number=outbound?"IRLEX 2968":"IRLEX 2969";
        assert(f.open(berg,tt,nullptr,0));RunPlan run;
        for(int i=0;*tt.label(i);++i)if(!strcmp(tt.label(i),number) && tt.plan({i,20261212}).n)run=tt.plan({i,20261212});
        assert(run.n>=2);auto origin=run.stop(0);
        const auto dep=run.clock(run.dep(0)),arr=run.clock(run.arr(run.n-1));
        log={};log.add({uint32_t(run.dep(0)),1000,{origin.east,origin.north},{},0,7,origin.id});
        if(outbound)assert(f.open(rigi,tt,nullptr,0));
        for(unsigned now:{1000u,601000u}){
            search(now);assert(count(number)==1);
            for(unsigned i=0;i<menu.list.total;++i)if(!strcmp(menu.row(i)->name,number)){
                auto row=menu.row(i);assert(row->train.line==berg && row->route.from.whole && row->route.to.whole);
                assert(!strcmp(row->route.from.name,outbound?"Luzern":"Engelberg") && row->route.from.seconds==dep);
                assert(!strcmp(row->route.to.name,outbound?"Engelberg":"Luzern") && row->route.to.seconds==arr);
            }
        }
    }
    // The express skips Hergiswil. At Luzern it must survive a search from the Engelberg branch.
    const int brunig=line("Br\xfc" "nig");assert(brunig>=0 && f.open(brunig,tt,nullptr,0));
    RunPlan express;
    for(int i=0;*tt.label(i);++i)if(!strcmp(tt.label(i),"LIX 2930") && tt.plan({i,20261212}).n)express=tt.plan({i,20261212});
    assert(express.n==10 && express.clock(express.dep(0))==54360 && express.clock(express.arr(9))==60840);
    auto turn=express.stop(7);
    assert(!strcmp(tt.name(turn.id),"Meiringen") && express.dep(7)-express.arr(7)==360);
    auto in=f.pose(brunig,turn.chain-120,1,6,field::Tracked),out=f.pose(brunig,turn.chain+120,1,6,field::Tracked);
    assert(field::dot(in.d,out.d)<-.8f && field::norm(in.p-out.p)<45);
    // This graph ends 156 m west of the station reference. Require a hit inside the live search radius.
    auto platformHit=f.on(brunig,{turn.east,turn.north},{},0,0);
    assert(platformHit.line==brunig && std::abs(platformHit.loc.s-turn.chain)<1);
    for(int i:{8,7,1,0}){
        auto stop=express.stop(i);log={};log.add({uint32_t(express.dep(i)),1000,{stop.east,stop.north},{},0,7,stop.id});
        if(!i)assert(f.open(berg,tt,nullptr,0));
        search(1000);assert(count("LIX 2930")==1);
    }
    // On the inbound Brünig section the picker can already see the outgoing ICE.
    assert(f.open(brunig,tt,nullptr,0));auto ost=express.stop(9);
    log={};log.add({1797091140,1000,{ost.east,ost.north},{},0,7,ost.id});
    search(300000);assert(count("ICE 100")==1);
    auto lake=line("Thunersee");assert(lake>=0 && f.open(lake,tt,nullptr,0));
    for(unsigned k=0;k<tt.stations;++k){
        auto& a=tt.anchors[k];if(a.id!=8507483 && a.id!=8507100 && a.id!=8507000)continue;
        log={};log.add({a.id==8507483?1797092580u:a.id==8507100?1797093240u:1797094560u,1000,
                        {a.east,a.north},{},0,7,a.id});
        search(300000);assert(count("ICE 100")==1);
    }
    // IR26 keeps its identity as the table-local indices change at Bellinzona.
    assert(f.open(mountain,tt,nullptr,0));
    auto ir=[](const Timetable& tt){
        for(int i=0;*tt.label(i);++i)if(!strcmp(tt.label(i),"IR26 2319") && tt.plan({i,20261211}).n)return RunKey{i,20261211};
        return RunKey{};
    };
    auto k=ir(tt);assert(k.run>=0);s.pin(k);
    FieldTrips::Table continuation;assert(f.inspect(locarno,continuation,nullptr,0));
    auto key=ir(continuation.tt);assert(key.run>=0);auto leg=continuation.tt.plan(key);
    Position p{uint32_t((leg.dep(0)+leg.arr(1))/2),(leg.stop(0).chain+leg.stop(1).chain)*.5f,
               leg.stop(1).chain>leg.stop(0).chain?1:-1};
    assert(followSection(f,tt,s,aliases,locarno,p,nullptr,0));
    assert(f.active()==locarno && sameRun(s.selected,key) && s.service.candidates==1 && s.choices(tt,0).total==1);
    std::cout<<"Saturday Engelberg: both directions in the picker at departure and after a 10-minute GPS gap.\n";
    // On the calendar boundary, query the timed movement picker as well as From/To.
    assert(f.open(rigi,tt,nullptr,0));
    s={};log={};RunKey sunday;
    for(int i=0;*tt.label(i);++i)
        if(!strcmp(tt.label(i),"S3 21337") && tt.plan({i,20261213}).n)sunday={i,20261213};
    assert(sunday.run>=0);
    auto timetable=tt.plan(sunday);
    assert(timetable.dep(2)==1797153420 && !strcmp(tt.name(timetable.stop(2).id),"Meggen Zentrum"));
    for(unsigned j=2;j<=5;++j){
        auto first=timetable.stop(j).chain,last=timetable.stop(j+1).chain;
        auto at=f.pose(rigi,.5f*(first+last),first<last?1:-1,15,field::Tracked);
        uint32_t when=(timetable.dep(j)+timetable.arr(j+1))/2;
        uint32_t now=(when-1797153420)*1000;
        log.add({when,now,at.p,at.d,54,9});search(now);
        assert(count("S3 21337")==1);
    }
    search(log.last.tick+600000);assert(count("S3 21337")==1);

    // Walk into a station, wait for a later train, sleep, then board.
    // Time the first departure and the next arrival, but keep the earlier
    // platform visit out of the train clock in both the picker and fusion.
    s={};log={};const auto from=timetable.stop(2),to=timetable.stop(3);
    const auto dep=uint32_t(timetable.dep(2));
    auto sample=[&](int seconds,const Anchor& a,float displacement,float kmh){
        uint32_t now=uint32_t(1800+seconds)*1000,utc=dep+seconds;
        int dir=kmh>7.2f?timetable.direction():0;
        s.fix(tt,now,utc,kmh,a.chain+displacement,a.east+displacement,a.north,7,dir);
        log.add({utc,now,{a.east+displacement,a.north},{},kmh,7,s.place.id});
        log.stationEvents(s.events,aliases);
    };
    for(int t=-1625;t<-1600;++t)sample(t,from,0,t<-1619?13:0);
    Visit waiting;assert(s.meter.current_stop(waiting) && waiting.arrival_seen);
    assert(s.events.n==1 && s.events.items[0].presenceOnly && !s.trail.n);
    s.pause(200000);s.wake(1550000,1350000);
    for(int t=-250;t<68;++t)sample(t,from,0,0);
    search(s.lastAt);assert(count("S3 21337")==1);
    auto projected=log.project(f,b,rigi,tt,s);
    assert(projected.events.n==1 && projected.events.items[0].presenceOnly);
    assert(tt.match(projected.events,{},projected.p,{}, {},sunday).includes);
    for(int t=68;t<78;++t)sample(t,from,(t-68)*12*timetable.direction(),43);
    assert(s.events.n==2 && s.events.items[1].departure && s.events.items[1].utc==dep+68);
    assert(s.meter.visit_count==2 && s.meter.visits[0].arrival_seen);
    for(int t=150;t<170;++t)sample(t,to,0,t<154?15:0);
    assert(s.events.n==3 && !s.events.items[2].presenceOnly && !s.events.items[2].departure);
    search(s.lastAt);assert(count("S3 21337")==1 && !strcmp(menu.row(0)->name,"S3 21337"));
    auto fit=s.coast.fit(sunday,s.position.utc);assert(fit && fit->seconds>50 && fit->seconds<75);
    assert(s.useTrain(tt,sunday,s.lastAt));search(s.lastAt+600000);
    assert(menu.list.total==1 && count("S3 21337")==1);
    std::cout<<"First platform wait survives sleep, followed by a timed departure and arrival.\n";
}
