// SPDX-License-Identifier: GPL-3.0-only
// Build once. Optional second argument: directory for PBM images of the actual firmware compositor.
#include "../firmware/atlas_pro/src/trial_screen.h"
#include <cassert>
#include "portrait_preview.h"
#include "../firmware/atlas_pro/src/position_evidence.h"
#ifdef H752_RAIL_BOOK
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../firmware/atlas_pro/src/boarding_screen.h"
#endif
#include <iostream>
#include <map>
#include <string>
#include <vector>
#include "../firmware/atlas_pro/src/phone_screen.h"
using namespace ridebook;
using namespace badge;
using Bytes=std::vector<uint8_t>;

struct Memory {
    Bytes blobs[SavedSlots];bool fail=false,badAck=false,invalidRead=false;int writes=0;
    int read(unsigned i,uint8_t* out,size_t cap){
        auto& b=blobs[i];if(invalidRead || b.size()>cap)return -1;
        if(!b.empty())std::memcpy(out,b.data(),b.size());
        return int(b.size());
    }
    bool write(unsigned i,const uint8_t* p,size_t n){
        if(fail)return false;
        ++writes;blobs[i].assign(p,p+n);if(badAck){invalidRead=true;badAck=false;}return true;
    }
};
static void touchAndLight(){
    TouchReport r;
    assert(r.decode(0x90)==r.Home && r.decode(0)==r.None && r.decode(0x90)==r.Cancel);
    assert(r.decode(0x81)==r.Cancel && r.decode(0x80)==r.Up && r.decode(0x81)==r.Down);
    assert(r.decode(0x82)==r.Down && r.decode(0x83)==r.Cancel && r.decode(0x91)==r.Cancel && r.decode(0x90)==r.Cancel);
    assert(r.decode(0x80)==r.Up && r.decode(0x90)==r.Home);
    Navigation nav;
    for(View map:{View::Overview,View::Rail,View::Terrain,View::Endurance}){
        nav.enter(map);nav.home();assert(nav.view==View::Menu);nav.home();assert(nav.view==map);
        for(auto page:{View::Confirm,View::Settings,View::Evidence,View::Phone,View::SetClock,View::Board,View::Trains,View::Trip}){
            nav.enter(page);nav.home();assert(nav.view==map);
        }
    }
    for(unsigned i=0;i<unsigned(Choice::Dim);++i){auto r=menuRow(i);auto t=hit(View::Menu,86,r.y+28,0,0);
        assert(t.tap==Tap::Row && t.i==i);}
    for(unsigned i=unsigned(Choice::Phone);i<unsigned(Choice::Count);++i){auto r=menuRow(i);
        auto t=hit(View::Settings,86,r.y+28,0,0);assert(t.tap==Tap::Row && t.i==i);}
    assert(hit(View::Menu,344,60,0,0).tap==Tap::Dim && hit(View::Menu,480,60,0,0).tap==Tap::Bright);
    assert(hit(View::Menu,400,60,0,0).tap==Tap::None && hit(View::Menu,400,955,0,0).tap==Tap::None);
    assert(hit(View::Confirm,500,700,0,0).tap==Tap::Save && hit(View::Confirm,40,695,0,0).tap==Tap::ResetOnly);
    assert(hit(View::Confirm,472,50,0,0).tap==Tap::Menu && hit(View::Power,40,695,0,0).tap==Tap::Keep);
    assert(hit(View::Trains,70,200,7,12).i==5 && hit(View::Trains,70,360,7,12).tap==Tap::Train);
    assert(hit(View::Trip,478,54,0,0).tap==Tap::Menu);
    assert(portraitPoint(530,945,540,960).y==945 && portraitPoint(0,0,960,540).x==539 && portraitPoint(540,5,540,960).x<0);
    for(auto v:{View::Rail,View::Overview,View::Terrain}){
        assert(hit(v,532,951,0,0).tap==Tap::Picker && hit(v,4,920,0,0).tap==Tap::Picker);
        assert(hit(v,416,896,0,0,true).tap==Tap::Picker && hit(v,416,895,0,0,true).tap==Tap::Menu);
        assert(hit(v,416,919,0,0,false).tap==Tap::Menu && hit(v,416,952,0,0,true).tap==Tap::None);
    }
    TapGesture g;Point p{477,60};Target plus{Tap::Bright};g.contact(p,plus,true);g.contact(p,plus,true);
    assert(g.release()==plus && g.release().tap==Tap::None);
    g.contact(p,plus,true);g.contact({370,70},{Tap::Dim},true);assert(g.release().tap==Tap::None);
    g.contact(p,plus,false);assert(g.release().tap==Tap::None);
    g.contact(p,plus,true);g.cancel();assert(g.release().tap==Tap::None);
    unsigned nv=255,writes=0;LightLevel light;light.restore(nv);assert(light.level==0 && !light.duty());
    auto save=[&](unsigned n){nv=n;++writes;return true;};
    assert(!light.step(-1,save));for(int i=0;i<3;++i)assert(light.step(1,save));
    assert(!light.step(1,save) && !light.step(-1,[](unsigned){return false;}) && writes==3);
    LightLevel reboot;reboot.restore(nv);assert(reboot.level==3 && reboot.duty()==230);
    assert(reboot.step(-1,save) && nv==2);
}
static void buttons(){touchAndLight();
    Navigation n;
    for(View v:{View::Rail,View::Overview,View::Terrain,View::Trip,View::Power}){
        n.enter(v);assert(n.release(120,100)==Act::None && n.view==View::Menu);
    }
    n.enter(View::Menu);n.focus=Choice::Rail;
    for(unsigned i=0;i<unsigned(Choice::Count);++i){
        Choice choice=Choice(i);
        if(choice==Choice::Phone){assert(n.focus==Choice::Rail);n.enter(View::Settings);}
        assert(n.focus==choice);
        auto select=n;auto a=select.release(700,3000);
        if(choice==Choice::Endurance){assert(a==Act::None && select.view==View::Endurance && mapView(select.view));select.home();assert(select.focus==Choice::Endurance);select.home();assert(select.view==View::Endurance);}
        if(choice==Choice::Replay){assert(a==Act::ToggleReplay && select.view==select.lastMap);
            assert(hit(select.view,100,930,0,0).tap==Tap::Picker);select.home();select.home();assert(select.view==select.lastMap);}
        if(choice==Choice::Evidence){
            assert(select.view==View::Evidence && hit(select.view,300,884,0,0).tap==Tap::Density);
            assert(hit(select.view,300,400,0,4).tap==Tap::None && hit(select.view,300,400,0,5).tap==Tap::Paths);
            assert(select.release(800,4500)==Act::ToggleDensity && select.view==select.lastMap);
        }
        if(choice==Choice::BatteryTest){
            assert(select.view==View::BatteryTest && select.release(80,4000)==Act::TestNext && select.release(800,5000)==Act::TestSelect);
            assert(hit(select.view,90,706,0,0).tap==Tap::TestAwake && hit(select.view,390,706,0,0).tap==Tap::TestSleep);
        }
        assert((a==Act::ListTrains)==(choice==Choice::Trains));
        if(choice==Choice::Trains){select.release(90,3100);assert(select.sheet==1 && select.release(800,4500)==Act::PickTrain);}
        if(choice==Choice::Dim || choice==Choice::Bright)assert(select.view==View::Menu && a==(choice==Choice::Dim?Act::Dim:Act::Bright));
        else assert(a!=Act::Save && select.view!=View::Menu);
        if(choice==Choice::Power){
            assert(a==Act::None && select.view==View::Power);
            assert(hit(View::Power,85,704,0,0).tap==Tap::Keep);
            assert(hit(View::Power,388,704,0,0).tap==Tap::PowerOff);
            assert(hit(View::Power,300,600,0,0).tap==Tap::None);
            auto back=select;assert(back.release(80,4000)==Act::None && back.view==View::Menu);
            assert(select.release(800,4500)==Act::PowerOff);
        }
        if(choice==Choice::Reset){
            assert(select.view==View::Confirm && !select.timeout(17999));
            auto cancel=select;assert(cancel.release(180,4000)==Act::None && cancel.view==View::Menu);
            assert(select.release(800,4500)==Act::Save);select.saved(false,true);assert(select.view==View::Trip && select.notice==Notice::Failed);
            auto late=n;assert(late.release(2200,UINT32_MAX-900)==Act::None);
            assert(late.release(3000,15000)==Act::None && late.view==View::Menu);
        }
        n.release(100,3000);
    }
    assert(n.focus==Choice::Phone);
    n.enter(View::History);n.release(100,10);assert(n.sheet==1 && n.view==View::History);
    n.release(800,1000);assert(n.view==View::Menu && n.focus==Choice::History);
    n.enter(View::Trip);n.release(800,3000);assert(n.sheet==1 && n.view==View::Trip);
    n.saved(true,false);assert(n.sheet==0 && n.notice==Notice::Empty);
}
struct Rect {int x,y,w,h;};
static bool overlap(Rect a,Rect b){return a.w && b.w && a.x<b.x+b.w && b.x<a.x+a.w && a.y<b.y+b.h && b.y<a.y+a.h;}
struct Checked: CardInk {
    std::vector<Rect> texts,shapes;std::vector<std::string> captions;bool paint=true;
    bool says(const char* v)const{return std::find(captions.begin(),captions.end(),v)!=captions.end();}
    void clear(){texts.clear();shapes.clear();captions.clear();if(paint)CardInk::clear();}
    void text(int x,int y,int h,const char* s,int right=508){
        Rect a{x,y,int(std::strlen(s))*h/2,h};assert(x>=0 && x+a.w<=right && right<=540 && y>=0 && y+h<=952);
        for(auto b:texts)assert(!overlap(a,b));
        for(auto b:shapes)assert(!overlap(a,b));
        texts.push_back(a);captions.emplace_back(s);if(paint)CardInk::text(x,y,h,s,right);
    }
    void box(int x,int y,int w,int h){
        Rect a{x,y,w,h};assert(w>0 && h>0 && x>=0 && x+w<=540 && y>=0 && y+h<=952);
        for(auto b:texts)assert(!overlap(a,b));
        shapes.push_back(a);if(paint)CardInk::box(x,y,w,h);
    }
    void save(const std::string& folder,const std::string& name){
        preview::save(fb,folder,name);
    }
};
#ifdef H752_RAIL_BOOK
static void examplePicker(Checked& c,const std::string& folder,const char* image,const Timetable& tt,RunKey k,const RunPlan& p,const PickerEnds& ends){
    // Use real alternatives for one synthetic GPS observation two minutes late, halfway along a leg.
    TrainList best;unsigned pick=0;
    for(unsigned j=0;j+1<p.n;++j){float a=p.stop(j).chain,b=p.stop(j+1).chain;
        Position fix{uint32_t((p.dep(j)+p.arr(j+1))/2+120),(a+b)*.5f,b>a?1:-1};auto matches=tt.match({},{},fix);
        for(unsigned n=0;n<matches.n && n<3;++n)if(sameRun(matches.items[n].key,k) && matches.n>best.n){best=matches;pick=n+1;}}
    assert(best.n>=2);drawTrains(c,tt,best,pick,{},"",true,false,false,ends);c.save(folder,image);
}
static void pickerRoutes(Checked& c,const std::string& folder,const char* travel,const char* year,const Bytes& pilot){
    auto read=[](const char* path){std::ifstream f(path,std::ios::binary);assert(f);return Bytes(std::istreambuf_iterator<char>(f),{});};
    auto pack=read(travel),annual=read(year);FieldTrips fields;assert(fields.begin(pack.data(),pack.size()));
    Book book;auto raw=book.serviceEnds();PickerEnds ends;assert(raw.len && !ends.open(raw.p,raw.len-1) && ends.open(raw.p,raw.len));
    auto sites=book.stationPlaces();StationPlaces places;assert(places.begin(sites.p,sites.len));
    boarding::Screen s(fields,places);
    auto type=[&](View v,const char* q){
        for(;*q;++q){
            auto keys=v==View::SetClock?s.Digits:s.Letters;auto key=strchr(keys,*q);assert(key);
            auto i=unsigned(key-keys);auto r=keyRect(v,i);auto tap=hit(v,r.x+r.w/2,r.y+r.h/2,0,s.count(v));
            assert(tap.tap==Tap::Key && tap.i==i);s.key(v,i);
        }
    };
    assert(hit(View::Trains,380,54,0,1).tap==Tap::Find);
    s.open(View::Board);
    for(unsigned j=0;j<3;++j){
        auto r=relationRect(j);auto t=hit(View::Board,r.x+25,r.y+25,0,s.found);
        assert(t.tap==Tap::Relation && t.i==j);s.relation=boarding::Relation(j);
        s.paint(c,View::Board,0);
    }
    assert(s.delay==0);
    for(unsigned j=0;j<DelayBand::Count;++j){
        auto r=delayRect(j);auto t=hit(View::Board,r.x+25,r.y+25,0,s.found);
        assert(t.tap==Tap::Delay && t.i==j && r.y>=relationRect(0).y+relationRect(0).h &&
               r.y+r.h<=resultRow(View::Board,0).y && r.x+r.w<=510);
        s.chooseDelay(t.i);s.chooseDelay(t.i);assert(s.delay==j);
        s.paint(c,View::Board,0);
        for(auto name:{"0m","+5m","+15m","+30m","+1h"})assert(c.says(name));
        if(j==2)c.save(folder,"position-delay");
    }
    s.chooseDelay(0);s.relation=boarding::Relation::Here;
    for(unsigned off=0;off<s.found;off+=resultCount(View::Board)){
        s.paint(c,View::Board,off);
        if(!off)c.save(folder,"board");
        for(unsigned j=0;j<resultCount(View::Board) && off+j<s.found;++j){
            auto r=resultRow(View::Board,j);auto t=hit(View::Board,50,r.y+25,off,s.found);
            assert(t.tap==Tap::Result && t.i==j);
        }
    }
    type(View::Board,"luzern");assert(s.found);s.start=s.hits[0];assert(!strcmp(s.dir.name(s.start),"Luzern"));
    s.open(View::SetClock);s.text[0]=0;type(View::SetClock,"121220261506");s.paint(c,View::SetClock,0);c.save(folder,"local-time");
    s.error=true;s.paint(c,View::SetClock,0);
    WorldZones empty;s.settingsClock(empty,-1,1797251400);
    assert(s.standalone && s.clockUTC(empty)==1797251400);
    s.paint(c,View::SetClock,0);assert(c.says("UTC"));c.save(folder,"date-time");
    s.key(View::SetClock,0);assert(!s.prefilled && strlen(s.text)==9 && s.text[8]=='1');
    constexpr uint32_t dep=1797084360;
    s.dir.scan(annual.data(),annual.size(),s.start,boarding::Count,dep);
    s.open(View::Alight);type(View::Alight,"int");s.paint(c,View::Alight,0);c.save(folder,"alight");
    assert(s.found);s.end=s.hits[0];assert(!strcmp(s.dir.name(s.end),"Interlaken Ost"));
    s.dir.scan(annual.data(),annual.size(),s.start,s.end,dep);
    s.open(View::Departures);s.paint(c,View::Departures,0);assert(c.says("15:06  LIX 2930") && c.says("16:54  Interlaken Ost"));
    c.save(folder,"departures");
    {
        auto row=s.dir.rows[0];Timetable line;assert(fields.open(row.line,line,nullptr,0));auto q=line.plan(row.key);
        RideSession trip;PositionEvidence info;RailFusion bank;
        boarding::Screen onward(fields,places);onward.relation=boarding::Relation::Next;
        onward.open(View::Board);strcpy(onward.text,"interlaken ost");onward.filter(View::Board);
        onward.paint(c,View::Board,0);c.save(folder,"position-next");
        onward.start=onward.hits[0];onward.dir.scan(annual.data(),annual.size(),onward.start,onward.start,row.arr-120,onward.relation);
        assert(onward.dir.n);onward.open(View::Departures);
        onward.paint(c,View::Departures,0);c.save(folder,"position-arrivals");
        drawEvidence(c,info,trip,line,0,0,false,0,0,0);c.save(folder,"position-wait");
        // Two phases share one trace. A third hypothesis has its own
        // origin, 24 m ahead on a parallel track digitised in reverse.
        {
            PositionDensity law;
            law.add({},0,2,.4f,false);law.add({},0,2,.35f,false);law.add({},0,2,.25f,false);
            MapAxes axes;
            axes.origin[0]=axes.origin[1]={1,1,0};axes.origin[2]={2,-1,0};
            axes.trace=[](const void*,field::Axis a,float s,float*){
                return field::Pose{{(a.id==1?0.f:24.f)+s*a.dir,4.f*a.id},{float(a.dir),0},0,a.id,field::Tracked};};
            info.read(line,trip,bank,{},0,{},"card-track",-1,false,false,&law,&axes);
            assert(info.profiles.count==2 && info.profiles.lane(1)==0 && info.profiles.lane(2)==1);
            assert(fabsf(info.column(0,0,1)-3*info.column(1,24,1))<.00001f);
            assert(!info.column(1,0,1) && !info.column(0,24,1));
            float total=0;
            for(int j=-59;j<=59;++j)for(int k=0;k<2;++k)total+=info.column(k,j,info.span()/59);
            assert(fabsf(total-1)<.00001f);
            drawEvidence(c,info,trip,line,0,0,true,0,0,0);
            assert(c.says("+24 m") && c.says("4 m L") && c.says("Marker"));c.save(folder,"position-tracks");
            info.density.paths[0].mass=.9996f;info.density.paths[1].mass=.0003f;info.density.paths[2].mass=.0001f;
            drawEvidence(c,info,trip,line,0,0,true,0,9,-1);
            assert(c.says(">99.9%  [1] GPS") && c.says(" <0.1%  [2] GPS"));
            // Split the point at the stop once per route, after summing phases.
            law.clear();law.add({},7,0,.4f,true);law.add({},7,0,.35f,true);law.add({},7,0,.25f,true);
            assert(info.profiles.mass(law,0,7,7,true)==.75f && info.profiles.mass(law,1,7,7,true)==.25f);
        }
        trip.started=true;trip.selected=row.key;
        trip.hint=row;trip.hint.utcMs=(q.arr(3)+21)*1000;
        auto clock=bank.at(line,trip,{},1000);
        info.read(line,trip,bank,{},1000,clock,"rider-schedule",clock.point.chain,true,true);
        assert(info.density.n==1 && info.clockOnly);
        drawEvidence(c,info,trip,line,1000,0,false,0,0,12);c.save(folder,"position-plan");
        info.estimate.views=3;info.estimate.reports=4320;info.estimate.shift=-3599;info.estimate.positionSpread=10235;
        drawEvidence(c,info,trip,line,1000,0,true,1,1,12);
        assert(c.says("Timetable + reception") && c.says("RF 4320 / sky 3 / shift -3599 s / spread 10235 m"));
        c.save(folder,"position-sky");
        TunnelAnchor a{{uint32_t(q.arr(3)+22),q.stop(3).chain+149,1},1000,0,0,1.8f,18};
        for(auto now:{7100u,121000u,601000u}){
            auto e=bank.at(line,trip,a,now);
            info.read(line,trip,bank,a,now,e,"scheduled-stop",e.point.chain,true,false);
            assert(info.density.n==2 && !info.clockOnly);
            drawEvidence(c,info,trip,line,now,0,true,1,0,12);
            if(now==7100)c.save(folder,"position-giswil");
        }
        for(unsigned j=0;j<30;++j)info.density.add(row.key,a.fix.chain+j*63,90,.8f,j%2);
        for(unsigned j=0;j<9;++j)drawEvidence(c,info,trip,line,610000,j,false,12,10,26);
        c.save(folder,"position-many");
        a.fix.utc+=160;a.at+=160000;a.fix.chain+=650;a.mps=13;
        auto e=bank.at(line,trip,a,a.at+85000);
        info.read(line,trip,bank,a,a.at+85000,e,"scheduled-run",e.point.chain,true,false);
        drawEvidence(c,info,trip,line,a.at+85000,0,false,1,4,12);c.save(folder,"position-run");
        // Spiez: one train, with some mass still approaching and some at the platform.
        bool shown=false;
        for(unsigned j=0;j<fields.count() && !shown;++j){
            assert(fields.open(j,line,nullptr,0));
            for(int k=0;*line.label(k);++k)if(!strcmp(line.label(k),"ICE 100")){
                trip.changeLine();trip.selected={k,20261212};q=line.plan(trip.selected);
                if(q.n!=6 || q.dep(0)!=1797091140)continue;
                float mean=(q.stop(2).chain-q.stop(1).chain)/(q.arr(2)-q.dep(1));
                a={{uint32_t(q.dep(1)+480),q.stop(1).chain+480*mean,1},1000,0,0,mean,15};
                uint32_t now=a.at+1000*(q.arr(2)-a.fix.utc-10);
                e=bank.at(line,trip,a,now);
                info.read(line,trip,bank,a,now,e,"scheduled-run",e.point.chain,true,false);
                assert(info.density.n==1 && info.centre==info.density.median());
                drawEvidence(c,info,trip,line,now,0,true,0,0,0);
                float mass=info.density.paths[0].atStop;
                assert(mass>.1f && mass<.5f);
                std::string label=std::to_string(lroundf(100*mass))+"% stop";
                assert(c.says("Median") && c.says(label.c_str()));c.save(folder,"position-spiez");shown=true;break;
            }
        }
        assert(shown);
    }
    s.dir.scan(annual.data(),annual.size(),s.start,boarding::Count,dep);
    for(unsigned off=0;off<s.dir.n;off+=Results)s.paint(c,View::Departures,off);
    Timetable tt;unsigned ir26=0,italy=0,tested=0,variants=0;
    for(int line=-2;line<int(fields.count());++line){
        if(line==-2)assert(tt.load(pilot.data(),pilot.size()));else assert(fields.open(line,tt,annual.data(),annual.size()));
        for(int run=0;*tt.label(run);++run){const char* title=tt.label(run);PickerRoute previous{};bool saw=false;
            for(unsigned date:{20261209u,20261210u,20261211u,20261212u,20261213u,20261214u,20261215u,20270421u,20320812u}){
                RunKey k{run,date};auto p=tt.plan(k);if(!p.n)continue;auto both=ends.route(tt,k,p);
                if(saw && (both.from.seconds!=previous.from.seconds || both.to.seconds!=previous.to.seconds ||
                    std::strcmp(both.from.name,previous.from.name) || std::strcmp(both.to.name,previous.to.name)))++variants;
                previous=both;saw=true;
                bool swiss=line>=0 && date==20261211 && !std::strcmp(title,"IR26 2319");
                bool coast=line>=0 && !std::strcmp(fields.title(line),"Ponente") && !std::strcmp(title,"IC 633") && (date==20261211 || date==20261213);
                bool pilotCase=line<0 && !std::strcmp(title,"IR35 2363") && date==20261210;
                bool selected=swiss || coast || pilotCase || (run%2);c.paint=swiss || coast || pilotCase;
                TrainList list;list.offer({k,p.stop(1).id,0,-1000},{});list.service.guess=k;
                drawTrains(c,tt,list,selected?2:1,selected?k:RunKey{},"",true,true,p.typical,ends);
                assert(c.says(selected?"Selected":"Guess"));++tested;
                if(swiss){assert(c.says("10:04  From Basel SBB") && c.says("14:27  To Locarno"));++ir26;
                    if(!std::strcmp(fields.title(line),"Gotthard mountain"))examplePicker(c,folder,"picker-ir26",tt,k,p,ends);}
                if(coast){assert(c.says(date==20261213?"07:09  From Milano Centrale":"07:10  From Milano Centrale") && c.says("11:04  To Ventimiglia"));++italy;
                    if(date==20261213)examplePicker(c,folder,"picker-ponente",tt,k,p,ends);}
                if(pilotCase)assert(c.says("08:38  From Bern") && c.says("11:48  To Chur"));
            }
        }
    }
    c.paint=true;assert(ir26>=4 && italy==2 && tested>20000 && variants);
    // With a different edition, the same row number must use this table's own mapped boundaries.
    assert(tt.load(pilot.data(),pilot.size()));auto k=tt.match({},{},{1796857200+37000,4500,1}).items[0].key;
    auto p=tt.plan(k);assert(p.n);tt.checksum^=0x10000;auto fallback=ends.route(tt,k,p);
    assert(!fallback.from.whole && !fallback.to.whole && fallback.from.seconds==p.clock(p.dep(0)) && fallback.to.seconds==p.clock(p.arr(p.n-1)));
    TrainList invalid;invalid.offer({{k.run,19700101},0,0,INT16_MIN},{});drawTrains(c,tt,invalid,1,{},"",false,false,false,ends);
    assert(c.says("Endpoint times unavailable."));
    std::cout<<tested<<" dated picker rows within bounds; IR26 on "<<ir26<<" sections, IC 633 both editions, "<<variants<<" endpoint changes.\n";
}
#endif
static Anchor station(const Timetable& tt,uint32_t id){
    for(unsigned i=0;i<tt.stations;++i)if(tt.anchors[i].id==id)return tt.anchors[i];
    assert(false);return {};
}
static RideSession observations(const Timetable& tt){
    // Independent stop lengths: already aboard at Zürich, 83 s at Thalwil and 47 s at Wädenswil.
    constexpr int dep[]={36900,37440,38040},len[]={55,83,47};
    constexpr uint32_t ids[]={8503000,8503202,8503206},zero=1796857200;
    RideSession s;int first=dep[0]-len[0];
    for(int t=first;t<=dep[2]+3;++t){
        uint32_t now=(t-first)*1000;s.idle(now);
        if(t>=37100 && t<37120)continue;
        int k=-1;for(int i=0;i<3;++i)if(t>=dep[i]-len[i] && t<dep[i])k=i;
        Anchor a=k<0?Anchor{0,NAN,0,0}:station(tt,ids[k]);
        float speed=k<0?float(80+35*std::sin(.025*(t-first))+15*std::sin(.08*(t-first))):0.f;
        if(k<0)for(int j=0;j<3;++j)if(t>=dep[j] && t<=dep[j]+3){
            a=station(tt,ids[j]);a.chain+=(t-dep[j])*12.f;
        }
        s.fix(tt,now,zero+t,speed,a.chain,a.east,a.north,7,speed>0?1:0);
    }
    assert(s.meter.visit_count==3 && !s.meter.visits[0].arrival_seen && s.meter.visits[1].observed_ms()==83000);
    assert(s.meter.visits[2].observed_ms()==47000 && s.meter.missing_ms()==21000);
    assert(s.meter.moving_quantile(50)>65 && s.meter.moving_quantile(50)<95 && s.meter.moving_quantile(90)>s.meter.moving_quantile(50)+12);
    assert(s.events.n==5 && s.service.run>=0 && !std::strcmp(tt.label(s.service.run),"IR35 2363"));
    assert(s.service.delay==180 && s.service.date==20261210);
    return s;
}
static void progressCard(const Timetable& tt,RideSession ride,Checked& c,const std::string& folder){
    auto a=station(tt,8503206),b=station(tt,8503209);auto begin=ride.lastAt,utc=ride.lastUtc;
    unsigned seconds=1796857200u+38400-utc;
    float progress=LegSpeed::scheduled(b.chain-a.chain,480).at(240).metres;
    for(unsigned j=1;j<=seconds;++j){float f=progress*j/(seconds*(b.chain-a.chain));
        ride.fix(tt,begin+1000*j,utc+j,progress*3.6f/seconds,a.chain+f*(b.chain-a.chain),
                 a.east+f*(b.east-a.east),a.north+f*(b.north-a.north),7,1);
    }
    assert(ride.progress(tt,ride.lastAt).seconds==300 && ride.service.delay==180 && ride.meter.visit_count==3);
    drawTrip(c,ride,tt,ride.lastAt,Notice::None);
    assert(c.says("Est. 5 min late") && c.says("Last: left W\xe4" "denswil, 3 min late") && c.says("Plan: ~10:35 here; Pf\xe4" "ffikon SZ 10:39"));
    c.save(folder,"trip-progress");
    drawTrip(c,ride,tt,ride.lastAt+4000,Notice::None);assert(!c.says("Est. 5 min late") && c.says("Waiting for a route fix"));
    auto list=ride.choices(tt,ride.lastAt);assert(list.n==1 && ride.useTrain(tt,ride.service,ride.lastAt));
    const char* heading="Waiting for GPS.";
    drawTrains(c,tt,{},1,{},"Waiting for a dated GPS fix on the railway.");
    for(unsigned i=0;i<list.n+2;++i){drawTrains(c,tt,list,i,ride.reference(),heading);
        if(i>=2 && list.items[i-2].key.run==ride.reference().run)c.save(folder,"choose-train");}
}
static void ambiguousCard(Checked& c,const Timetable& tt){
    RideSession s;s.started=true;s.lastAt=1000;s.lastUtc=1796857200+37000;s.position={s.lastUtc,4500,1};
    s.service.candidates=18;s.service.estimateAt=s.lastUtc;
    auto check=[&](int a,int b,const char* phrase){s.service.lowMinutes=a;s.service.highMinutes=b;
        drawTrip(c,s,tt,s.lastAt,Notice::None);assert(c.says("18 trains still fit") && c.says(phrase));};
    check(0,0,"Est. on time");check(-2,-2,"Est. 2 min early");check(2,32,"Est. 2 to 32 min late");
    check(-18,-1,"Est. 1 to 18 min early");check(-1000,1110,"Est. 1000 min early to 1110 min late");
    drawTrip(c,s,tt,s.lastAt+4000,Notice::None);assert(c.says("Waiting for a dated fix on the railway."));
    auto key=tt.match({},{},s.position).items[0];assert(key.key.run>=0);
    key.minutes=-1000;TrainList one;one.offer(key,{});drawTrains(c,tt,one,1,{},"");
    assert(c.says("Est. 1000 min early"));
    drawTrains(c,tt,one,2,key.key,"",true,false,true,{},[](RunKey,const char*& name){
        name="A train name of up to 31 chars!";
        PickerEnd e{"A long station name with a platform number",84600,true,true};return PickerRoute{e,e};});
    MeasuredStops stops;stops.n=1;stops.visits[0].last_ms=25000;
    strcpy(stops.names[0],"A long station name with a platform");
    drawTrip(c,s,tt,s.lastAt,Notice::None,0,"123456789012345678901234567890123456789012345678901234567890123",
             "A train name of up to 31 chars!",true,&stops);
    assert(c.says("25 s+") && c.says(stops.names[0]));
    RideSession foot;foot.connection(60000,1797000000);
    foot.idle(125000);assert(foot.started && foot.elapsed(135000)==75000 && !foot.meter.moving_ms);
    drawTrip(c,foot,tt,135000,Notice::None,0,"","",false,nullptr,false,75000,true);
    assert(c.says("Between trains") && c.says("1m 15s") && !c.says("GPS gap. Waiting for a fix."));
    bool stored=false;assert(foot.split(135000,[&](const RideMeter& end){
        stored=true;return end.elapsed_ms==75000 && !end.observed_ms && !end.visit_count;
    }) && stored);
    drawConfirm(c,s,tt,s.lastAt,"A train name of up to 31 chars!",&stops);
    assert(c.says("Reset only") && c.says("Save and reset") && !c.says("Cancel"));
    for(auto selected:{RunKey{},key.key}){
        drawTrains(c,tt,one,1,selected,"",true,false,false,{},nullptr,true,true,true);
        assert(c.says("Change trains") && !c.says("Use automatic") && c.says("Back to map"));
        assert(hit(View::Trains,270,344,1,one.rows(true)).i==1);
        assert(hit(View::Trains,270,464,1,one.rows(true)).i==2);
    }
    TrainList l;for(unsigned i=0;i<18;++i)l.offer(key,{});
    for(unsigned i=0;i<l.rows(false);++i)drawTrains(c,tt,l,i,{},"");
    assert(c.says("More matches") && c.says("Showing matches 1 to 16 of 18."));
    l.skipped=16;l.n=2;drawTrains(c,tt,l,3,{},"");assert(c.says("First matches"));
    drawTrains(c,tt,{},0,{},"No service fits the observations yet.");assert(c.says("Back to trip") && !c.says("Use automatic"));
    drawTrains(c,tt,{},1,key.key,"No service fits the observations yet.");assert(c.says("Use automatic"));
}
static void calendar(Timetable& tt,const Bytes& rdt){
    assert(tt.load(rdt.data(),rdt.size()) && tt.stations==32 && !std::strcmp(tt.name(8503206),"W\xe4" "denswil"));
    const uint32_t ids[]={8503000,8503202,8503206};const int times[]={36900,37440,38040};
    for(uint32_t zero:{1796857200u,1797116400u}){
        Evidence h;Service s;
        for(int i=0;i<3;++i){assert(h.add({ids[i],zero+times[i],true}));
            assert(!h.add({ids[i],zero+times[i],true}));s=tt.match(h,{},{}).service;
            if(i<2)assert(s.run<0 && s.candidates>1);
        }
        assert(s.run>=0 && std::string(tt.label(s.run))=="IR35 2363" && s.delay==180);
        assert(s.date==(zero==1796857200?20261210u:20261213u));
        // A newly measured 12-minute delay after a signal stop keeps an identified service.
        auto extended=h;extended.add({8503209,zero+38340+720,false});
        auto kept=tt.match(extended,{},{},s).service;assert(kept.run==s.run && kept.date==s.date && kept.delay==720 && kept.call==s.call+1);
        auto contrary=h;contrary.add({8503202,zero+38340+720,false});assert(tt.match(contrary,{},{},s).service.run!=s.run);
        auto same=h;same.items[0].station=same.items[1].station=same.items[2].station;assert(tt.match(same,{},{}).service.run<0);
    }
    assert(tt.covers(tt.first) && !tt.covers(tt.first-1) && tt.covers(tt.until-1) && !tt.covers(tt.until));
    auto broken=rdt;broken[9]^=1;Timetable reject;assert(!reject.load(broken.data(),broken.size()) && !reject.stations);
    broken=rdt;broken.back()^=0x40;assert(!reject.load(broken.data(),broken.size()));
    assert(!reject.load(rdt.data(),rdt.size()-1));
}
static void sleepAndGaps(const Timetable& tt){
    auto a=station(tt,8503202);RideSession s;
    s.fix(tt,400,0,NAN,a.chain,a.east,a.north,6);assert(!s.started);
    for(int j=0;j<=12;++j)s.fix(tt,500+1000*j,0,0,a.chain,a.east,a.north,6);
    Visit v;assert(s.meter.current_stop(v) && !s.events.n);
    s.pause(12500);assert(s.meter.visit_count==1 && !s.meter.current_stop(v));
    s.wake(330,60000);assert(s.elapsed(330)==72000 && s.meter.missing_ms()==60000);
    s.fix(tt,1330,tt.until+86400,0,a.chain,a.east,a.north,6);
    for(int j=1;j<=10;++j)s.fix(tt,1330+j*1000,tt.until+86400+j,0,a.chain,a.east,a.north,6);
    assert(s.meter.current_stop(v) && !v.arrival_seen && v.observed_ms()==10000 && s.service.run<0);
    s.idle(16000);assert(s.inGap && !s.meter.current_stop(v) && s.meter.visit_count==2);
}
static void journal(const Timetable& tt,RideSession ride,Checked& c,const std::string& folder){
    Memory store;SavedRide page;readHistory(store,0,page);assert(page.ok && !page.count);drawSaved(c,page,tt);
    auto archive=[&](const RideMeter& end){
        Identity id{0,ride.startUtc,ride.service.date,uint32_t(ride.service.run),tt.tag,tt.label(ride.service.run)};
        return saveRide(store,end,id,ride.pendingSequence)==Save::Ok;
    };
    uint32_t now=ride.lastAt+700;store.fail=true;assert(!ride.split(now,archive) && ride.meter.visit_count==3);
    store.fail=false;store.badAck=true;assert(!ride.split(now,archive) && ride.events.n==5);
    store.invalidRead=false;assert(ride.split(now+1000,archive) && !ride.started && !ride.events.n && ride.service.run<0);
    assert(ride.split(now+1001,archive) && store.writes==2); // same slot after uncertain acknowledgement; empty split writes nothing
    ride.fix(tt,now-300,0,10,NAN,0,0,4);assert(!ride.started); // pre-split UART data
    ride.fix(tt,now+1200,0,10,NAN,0,0,4);assert(ride.started && !ride.meter.elapsed_ms);
    readHistory(store,0,page);assert(page.ok && page.count==1 && page.visits()==3 && u32(page.bytes+8)==1);
    assert(page.visit(0).observed_ms()==55000 && page.visit(2).observed_ms()==47000);
    drawSaved(c,page,tt);c.save(folder,"saved-ride");
    history::Window window{{"Nice-Ville",4370400,726000,1797444000,2000,history::Station::Timetable},
                           {"Shanklin",5063000,-118000,1797532260,88262000,history::Station::Measured}};
    drawSaved(c,page,tt,nullptr,true,0,&window);
    assert(c.says("Nice-Ville") && c.says("Shanklin") && c.says("24h 31m") && c.says("Full log"));
    c.save(folder,"saved-stations");
    std::memset(window.from.name,'A',39);std::memset(window.to.name,'Z',39);
    WorldZones empty;drawSaved(c,page,tt,nullptr,true,400,&window,&empty);
    assert(c.says(window.from.name) && c.says(window.to.name));
    RideMeter six;
    for(unsigned i=0;i<6;++i){uint32_t t=i*15000;six.fix(t,30,0);
        for(unsigned j=1;j<=9;++j)six.fix(t+j*1000,0,8503202);
        six.fix(t+10000,11,0);six.fix(t+11000,30,0);}
    assert(six.visit_count==6);
    for(unsigned n=2;n<=12;++n){uint32_t reserved=0;Identity id{0,0,0,UINT32_MAX,tt.tag,""};
        assert(saveRide(store,six,id,reserved)==Save::Ok && reserved==n);}
    for(unsigned i=0;i<17;++i){readHistory(store,i,page);assert(page.ok && page.count==8 && page.sheet==i%2 && u32(page.bytes+8)==12-(i%16)/2);
        drawSaved(c,page,tt);}
    store.blobs[0][10]^=8;readHistory(store,1,page);assert(!page.ok);drawSaved(c,page,tt);
    uint32_t reserved=0;assert(saveRide(store,six,{0,0,0,0,0,""},reserved)==Save::Failed && !reserved);
}
int main(int argc,char** argv){
    assert(argc>=2);std::string folder=argc>2?argv[2]:"";std::ifstream f(argv[1],std::ios::binary);
    Bytes b{std::istreambuf_iterator<char>(f),{}};assert(b.size()>8 && !std::memcmp(b.data(),"FATL",4));
    std::map<std::string,Bytes> parts;
    for(unsigned i=0;i<u16(b.data()+6);++i){auto e=b.data()+8+16*i;size_t off=u32(e+4),len=u32(e+8);assert(off+len<=b.size());
        std::string key((const char*)e,4);parts[key]=Bytes(b.begin()+off,b.begin()+off+len);assert(record_crc(b.data()+off,len)==u32(e+12));}
    Timetable tt;calendar(tt,parts.at("SCHD"));buttons();sleepAndGaps(tt);
    Bytes fb(64800+32,0xd3);Checked c{};c.fb=fb.data()+16;
    int i=0;for(auto base:{"FONT","F024","F032"}){int h=16+8*i;c.faces[i]={parts.at(base).data(),parts.at("UX"+std::to_string(h)).data()};++i;}
#ifdef H752_RAIL_BOOK
    if(argc>=5)pickerRoutes(c,folder,argv[3],argv[4],parts.at("SCHD"));
#endif
    for(unsigned n=0;n<unsigned(Choice::Count);++n)for(unsigned light=0;light<4;++light)drawMenu(c,Choice(n),light);
    phone::Panel panel;
    for(unsigned i=phone::Idle;i<=phone::Received;++i){
        panel.change(phone::Screen(i),12345);panel.paint(c);
        auto confirm=hit(View::Phone,414,705,0,panel.edition);
        assert(confirm.tap==Tap::PhoneRight && confirm.i==panel.edition);
        if(i==phone::Compare)c.save(folder,"pair");
    }
    panel.enabled=panel.linked=true;panel.paint(c);c.save(folder,"linked");
    for(auto page:{phone::Miss,phone::Limited,phone::Coarse,phone::SearchingGPS}){
        panel.change(page,page==phone::Miss?45:page==phone::Limited?1439:65535);panel.paint(c);
        if(page==phone::Limited){assert(c.says("Try again at 23:59 (phone time)."));c.save(folder,"limit");}
        if(page==phone::Miss)c.save(folder,"gps-miss");
    }
    assert(hit(View::Phone,451,495,0,panel.edition).tap==Tap::PhoneAuto);
    assert(hit(View::Phone,451,350,0,panel.edition).tap==Tap::PhoneFix);
    drawMenu(c,Choice::Evidence);assert(c.says("Position evidence"));c.save(folder,"position-menu");
    drawMenu(c,Choice::Replay,1,true);assert(c.says("Walensee replay"));c.save(folder,"gps-replay-menu");
    drawMenu(c,Choice::Endurance);assert(c.says("Endurance map"));c.save(folder,"endurance-menu");
    drawMenu(c,Choice::BatteryTest);assert(c.says("Battery test"));c.save(folder,"settings");
    drawMenu(c,Choice::Settings);assert(c.says("Settings"));c.save(folder,"main-menu");
    trial::Result result;trial::SleepResult sleep;
    drawTrial(c,result,sleep,0,true,"Ready on battery.");c.save(folder,"battery-test");
    drawTrial(c,result,sleep,1,false,"Unplug USB to start a battery test.");assert(!c.says("Full: ~2 h 10"));
    result.tag=trial::RunTag;for(auto& r:result.rows){r.ms=40000;r.uwMs=uint64_t(r.ms)*550000;}
    result.rows[2]={};result.rows[2].skipped=-1;
    sleep={trial::SleepTag,1,trial::SleepMs,1560,1554};
    for(unsigned i=0;i<3;++i)drawTrial(c,result,sleep,i,true,"Results saved. Sleeping again in one minute.",true);
    assert(c.says("skip") && c.says("550"));c.save(folder,"battery-results");
    for(unsigned i=0;i<trial::Steps;++i){c.clear();trialBand(c,i);}
    drawTrialSleep(c);c.save(folder,"battery-sleep");
    for(auto state:{OffPage::Usb,OffPage::Battery,OffPage::Unknown,OffPage::SaveError,OffPage::SwitchError}){
        drawPower(c,state);assert(c.says("Cancel") && c.says("Power off")== (state==OffPage::Battery));
        if(state==OffPage::Usb)c.save(folder,"power-usb");
        if(state==OffPage::Battery)c.save(folder,"power-battery");
    }
    for(auto state:{DrivePage::Connect,DrivePage::Replay,DrivePage::Busy,DrivePage::Ready,
                    DrivePage::Failed,DrivePage::Read,DrivePage::Write,DrivePage::StartError}){
        drawDrive(c,state);
        assert(c.says("Read & write")== (state==DrivePage::Ready || state==DrivePage::Write));
        assert(c.says("Read only")== (state==DrivePage::Ready || state==DrivePage::Read));
        if(state==DrivePage::Ready)c.save(folder,"usb-drive");
        if(state==DrivePage::Write)c.save(folder,"usb-write");
    }
    drawOff(c);assert(c.says("Powered off"));c.save(folder,"powered-off");
    RideSession empty;drawConfirm(c,empty,tt,5000);drawTrip(c,empty,tt,3000000,Notice::None);
    ambiguousCard(c,tt);auto ride=observations(tt);drawConfirm(c,ride,tt,ride.lastAt);c.save(folder,"reset-trip");
    drawTrip(c,ride,tt,ride.lastAt,Notice::None);c.save(folder,"trip-details");progressCard(tt,ride,c,folder);journal(tt,ride,c,folder);
    // Stress all variable text, long station names, a page of partial visits and the last page.
    for(unsigned n=0;n<tt.stations;++n){
        auto& m=ride.meter;m.visit_count=RideMeter::Slots;
        for(auto& v:m.visits)v={tt.anchors[n].id,0,UINT64_C(4294967295000),false,false};
        ride.events.items[ride.events.n-1].station=tt.anchors[n].id;
        drawTrip(c,ride,tt,ride.lastAt,Notice::Failed,n);
    }
    assert(std::all_of(fb.begin(),fb.begin()+16,[](auto x){return x==0xd3;}) && std::all_of(fb.end()-16,fb.end(),[](auto x){return x==0xd3;}));
    std::cout<<"Menu, confirmation, two-edition service inference, measured stops, RTC gap, journal faults, pagination and portrait bounds passed.\n";
}
