// SPDX-License-Identifier: GPL-3.0-only
// Link the actual portrait book as _binary_book_bin_start/end. Use the firmware's RIDX, PATH and SCHD.
#include "../firmware/atlas_pro/src/ride_fix.h"
#include "../firmware/atlas_pro/src/trip_screens.h"
#include "portrait_preview.h"
#include "../firmware/atlas_pro/src/trip_strip.h"
#include "../firmware/atlas_pro/src/train_picker.h"
#include <set>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
using namespace ridebook;
constexpr uint32_t Day=1796857200;
static RunKey named(const Timetable& tt,Position p,const char* name){
    auto choices=tt.match({},{},p);
    for(unsigned i=0;i<choices.n;++i){auto k=choices.items[i].key;
        if(i)assert(choices.items[i].rank>=choices.items[i-1].rank);
        if(!std::strcmp(tt.label(k.run),name))return k;}
    std::fprintf(stderr,"Missing %s among %u choices\n",name,choices.n);std::abort();
}
struct Replay {
    badge::Book& map;Timetable& tt;badge::Part path;
    field::Pose point(float chain,int dir=1,float speed=0)const{
        int l=0,h=int(path.len/12)-1;
        auto at=[&](int i,int col){return badge::val<float>(path.p+i*12+4*col);};
        while(h-l>1){int m=(h+l)/2;if(at(m,2)<=chain)l=m;else h=m;}
        field::V a{at(l,0),at(l,1)},b{at(l+1,0),at(l+1,1)};auto tangent=(b-a)*(1/field::norm(b-a));
        return {a+tangent*(chain-at(l,2)),tangent*float(dir),speed,-1,field::Free};
    }
    void fix(RideSession& s,uint32_t tick,uint32_t utc,float chain,float speed,int dir=1,float sigma=7,
             field::V bias={},bool course=true,bool hasSpeed=true){
        auto pos=point(chain,dir,speed);auto raw=pos.p+bias;
        badge::NavFix r;r.unixSeconds=utc;r.speed=speed;r.sigma=sigma;r.hasCourse=course;r.hasSpeed=hasSpeed;
        badge::recordFix(map,tt,s,r,tick,raw,course?pos.d:field::V{});
        s.idle(tick);
    }
};
template<class Draw> static void render(Replay& sim,const std::string& folder,const char* name,Draw draw){
    if(folder.empty())return;
    std::vector<uint8_t> fb(field::Plane);badge::CardInk ink{fb.data(),{}};
    const char* names[]={"FONT","F024","F032"};const char* extras[]={"UX16","UX24","UX32"};
    for(unsigned i=0;i<3;++i)ink.faces[i]={sim.map.diagnostic(names[i]).p,sim.map.diagnostic(extras[i]).p};
    draw(ink);preview::save(fb.data(),folder,name);
}
static std::string line(badge::TripStrip& strip,const RideSession& s,const Timetable& tt,uint32_t now){
    char out[66];strip.format(out,s,tt,now);assert(std::strlen(out)<=65);return out;
}
static void gapRide(Replay& sim){
    constexpr float base=62000,vel=30;
    for(int dir:{1,-1}){
        field::Tracker<badge::Book> track(sim.map),splitEpoch(sim.map);RideSession s;badge::Location loc;field::Pose last{};
        auto observation=[&](int t,float chain,bool measured,float speed){
            auto p=sim.point(chain,dir,speed);field::Fix fix{float(t),p.p,measured?p.d*speed:field::V{},6,measured,measured?speed:-1};
            if(measured){splitEpoch.update({float(t),p.p+field::V{8,-5},{},11,false});splitEpoch.predict(t+.125f);}
            track.update(fix);splitEpoch.update(fix);
            splitEpoch.update({float(t),p.p+field::V{42,-21},{},8,false}); // late downgrade or repeat
            for(float q:{t+.1f,t+4.5f,float(t)}){
                auto a=track.predict(q),b=splitEpoch.predict(q);
                assert(a.edge==b.edge && a.state==b.state && a.v==b.v && field::norm(a.p-b.p)<.001f);
            }
            sim.fix(s,1000*t,Day+36900+t,chain,speed,dir,6,{},measured,measured);
            last=track.predict(t);loc=sim.map.projectedLocation(last,loc);
        };
        for(int t=1;t<=9;++t)observation(t,base+dir*t*vel,t!=7,vel);
        assert(std::fabs(last.v-vel)<1 && loc.dir==dir && std::fabs(loc.s-base-dir*9*vel)<8);
        float start=loc.s,v=last.v;unsigned n=s.events.n,visits=s.meter.visit_count;int page=-1,pans=0;
        for(int t=10;t<=309;++t){
            auto p=track.predict(t);loc=sim.map.projectedLocation(p,loc);
            assert(p.edge>=0 && sim.map.onRoute(p.edge) && (t<=12 || p.state==(t-9>field::UnassistedSeconds?field::Stale:field::Coasting)));
            assert(std::fabs(loc.s-start-dir*v*std::min(float(t-9),field::UnassistedSeconds))<12 && loc.dir==dir);
            auto uv=page<0?field::V{}:sim.map.page(page).pixel(p.p);
            if(sim.map.diagnostic("PRT2").len && (page<0 || uv.x<82 || uv.x>458 || uv.y<336 || uv.y>814)){
                auto next=sim.map.choose(p,loc);assert(next>0);pans+=page!=next;page=next;
                uv=sim.map.page(page).pixel(p.p);assert(uv.x>=24 && uv.x<=516 && uv.y>=52 && uv.y<=874);}
            s.idle(t*1000);
        }
        assert((!sim.map.diagnostic("PRT2").len || pans>=1) && s.inGap && !s.freshPosition(309000).utc && s.events.n==n && s.meter.visit_count==visits);
        float actual=loc.s-dir*1500;observation(310,actual,true,18);
        assert(std::fabs(loc.s-actual)<12 && last.v>17 && last.v<19);
        observation(311,actual+dir*11,true,0);auto stop=track.predict(610);
        assert(last.v==0 && field::norm(stop.p-last.p)<1);
        std::printf("Real book: direction %+d, 300 s with no GPS, %.0f m on rail, %d pages, 1.5 km correction on first returning fix.\n",dir,field::UnassistedSeconds*v,pans);
    }
}
static void fastTrain(Replay& sim,const std::string& folder){
    const auto& tt=sim.tt;constexpr int dep=36420,arr=39720; // IC3 765: 10:07 Zürich HB -> 11:02 Sargans, Dec 10
    constexpr float end=90493.f;
    auto schedule=LegSpeed::scheduled(end,arr-dep);
    float mid=schedule.at(1650).metres;
    RideSession s;auto tick=[](int t){return uint32_t(1000*(t+21));};RunKey train;
    for(int t=-20;t<0;++t){sim.fix(s,tick(t),Day+dep+120+t,0,0);
        if(t==-5)train=named(tt,s.freshPosition(tick(t)),"IC3 765");}
    assert(!s.events.n && s.reference().run<0 && train.date==20261210);
    unsigned prev=0;int firstAuto=-1;
    for(int t=0;t<=1650;++t){
        sim.fix(s,tick(t),Day+dep+120+t,mid*t/1650,t<1650?mid/1650:0);
        if(s.service.candidates!=prev){auto list=s.choices(tt,tick(t));prev=s.service.candidates;
            std::printf("IC3 replay +%d s: %u fit, %u active run/dates examined.\n",t,prev,list.examined);}
        if(s.service.run>=0 && firstAuto<0){firstAuto=t;assert(sameRun(s.service,train));}
    }
    assert(firstAuto<0 && s.selected.run<0 && s.service.candidates==3 && s.hasRange(tick(1650)));
    badge::TripStrip strip;auto guess=line(strip,s,tt,tick(1650));
    assert(s.service.guess.run>=0 && guess.find("3 possible  Guess: ")==0 && s.reference().run<0);
    assert(line(strip,s,tt,tick(1650)+300000).find("Last: 3 possible  Guess: ")==0);
    auto none=s;none.service={};assert(line(strip,none,tt,tick(1650))=="0 possible trains");
    none.service.candidates=2;assert(line(strip,none,tt,tick(1650))=="2 possible trains");
    auto list=s.choices(tt,tick(1650));
    std::set<std::string> labels;for(unsigned i=0;i<list.n;++i)labels.emplace(tt.label(list.items[i].key.run));
    assert((labels==std::set<std::string>{"IC3 563","IC3 765","RJX 165"}) && list.total==3);
    for(unsigned i=0;i<list.n;++i){auto item=list.items[i];auto name=std::string(tt.label(item.key.run));
        assert(item.minutes==(name=="IC3 765"?2:name=="IC3 563"?32:3));}
    std::printf("IC3 midway, without a selection: %d..%d min, %u active run/dates examined.\n",
                s.service.lowMinutes,s.service.highMinutes,list.examined);
    assert(s.service.lowMinutes==2 && s.service.highMinutes==32 && !s.hasRange(tick(1650)+4000));
    render(sim,folder,"auto-express",[&](auto& c){badge::drawTrip(c,s,tt,tick(1650),badge::Notice::None);});
    render(sim,folder,"matching-trains",[&](auto& c){badge::drawTrains(c,tt,list,0,{},"");});
    assert(s.useTrain(tt,train,tick(1650))); // Optional manual reference for the individual delay replay.
    auto reading=s.progress(tt,tick(1650));assert(reading.phase==Phase::Between && reading.toward==8509411 && reading.seconds==120);
    auto status=line(strip,s,tt,tick(1650));assert(status=="IC3 765  > Sargans  11:02  ~2m late");
    for(bool uncertain:{false,true})render(sim,folder,uncertain?"map-guess":"matched-map",[&](auto& c){
        auto pose=sim.point(mid,1,29);auto page=sim.map.choose(pose,{mid,1});
        assert(page>0 && sim.map.load(page,c.fb));std::vector<uint8_t> orig(c.fb,c.fb+field::Plane);
        badge::reserveTripStrip(c.fb);badge::clearTripStrip(c.fb);
        for(int x=0;x<540;++x){auto i=x*field::Stride;assert(!std::memcmp(c.fb+i+112,orig.data()+i+115,4));
            for(int j=116;j<120;++j)assert(c.fb[i+j]==0);}
        std::vector<uint8_t> base(c.fb,c.fb+field::Plane);field::Marker marker(base.data(),c.fb,badge::MapRows-badge::TripRows,540);
        sim.map.status(c.fb,"104 km/h  24%  \x7f 2h10",true);
        sim.map.clock(c.fb,"10:36",true);badge::paintTripLine(c,(uncertain?guess:status).c_str());
        auto uv=sim.map.page(page).pixel(pose.p);
        std::vector<uint8_t> footer(c.fb,c.fb+field::Plane);
        marker.move(895,199,0,false);marker.move(int(uv.y),539-int(uv.x),field::headingFor(sim.map.page(page).panelDir(pose.d)),false);
        for(int x=0;x<540;++x){int i=x*field::Stride;assert(!std::memcmp(c.fb+i+112,footer.data()+i+112,8));}
    });
    assert(reading.lower==dep+1770-arr && reading.upper==1770);
    assert(s.events.n==1 && s.events.items[0].departure);
    Event e;int observed;assert(s.lastComparison(tt,e,observed) && e.station==8503000 && observed==120);
    for(int t=1651;t<=1830;++t)sim.fix(s,tick(t),Day+dep+120+t,mid,0);
    reading=s.progress(tt,tick(1830));assert(reading.phase==Phase::Between && reading.seconds==300);
    assert(s.meter.visit_count==1 && s.events.n==1 && s.lastComparison(tt,e,observed) && observed==120);
    render(sim,folder,"express-progress",[&](auto& c){badge::drawTrip(c,s,tt,s.lastAt,badge::Notice::None);});
    assert(line(strip,s,tt,tick(1830))=="IC3 765  > Sargans  11:02  ~5m late");
    assert(line(strip,s,tt,tick(1830)+5000)=="IC3 765  > Sargans  11:02  last 2m late");
    auto held=s;
    auto unscheduled=held;unscheduled.events.add({8503206,held.lastUtc,false});
    assert(unscheduled.lastComparison(tt,e,observed) && e.station==8503000 && observed==120);
    assert(unscheduled.progress(tt,held.lastAt).seconds==300);
    float recovered=schedule.at(2475).metres;
    for(int t=1831;t<=2535;++t)sim.fix(s,tick(t),Day+dep+120+t,mid+(recovered-mid)*(t-1830)/705,(recovered-mid)/705);
    assert(s.progress(tt,tick(2535)).seconds==180 && s.events.n==1);
    assert(s.useTrain(tt,{},tick(2535)));
    assert((s.progress(tt,tick(2535)).phase==Phase::Between)==(s.service.run>=0));
    assert(s.useTrain(tt,train,tick(2535)));assert(s.progress(tt,tick(2535)).seconds==180);
    assert(!s.useTrain(tt,{train.run,19991231},tick(2535)));assert(s.reference().date==train.date);
    // A cached fix or coasting marker cannot keep an estimate alive. A fresh fix can restore it.
    s=held;assert(s.progress(tt,s.lastAt+RideMeter::MaxGap+1).phase==Phase::Unknown);
    s.pause(s.lastAt+5000);s.wake(400,20000);assert(s.progress(tt,400).phase==Phase::Unknown);
    sim.fix(s,1400,held.lastUtc+26,mid,0);assert(s.progress(tt,1400).seconds==326 && s.meter.missing_ms()>=25000);
    assert(s.lastComparison(tt,e,observed) && observed==120);
    for(int mode=0;mode<7;++mode){
        auto miss=held;uint32_t t=miss.lastAt+1000,utc=miss.lastUtc+1;
        sim.fix(miss,t,mode==0?0:mode==5?tt.until:utc,mid+(mode==6?15000:0),24,
                mode==1?-1:1,mode==2?80:7,mode==3?field::V{3000,3000}:field::V{},mode!=4);
        assert(miss.progress(tt,t).phase==Phase::Unknown);
        assert(sameRun(miss.selected,train) && miss.service.candidates==1);
    }
    auto gga=held;sim.fix(gga,held.lastAt+5000,0,mid,0,1,7,{},false,false);
    assert(gga.progress(tt,held.lastAt+5000).phase==Phase::Unknown);
    assert(!held.split(held.lastAt+1,[](const RideMeter&){return false;}));assert(held.progress(tt,held.lastAt).seconds==300);
    assert(held.split(held.lastAt+2,[](const RideMeter&){return true;}));assert(held.reference().run<0 && !held.position.utc);
    assert(line(strip,held,tt,held.lastAt).empty());
    mid=end-mid;
    auto back=named(tt,{Day+37620+1650-180,mid,-1},"IC3 566");auto plan=tt.plan(back);
    RideSession reverse;sim.fix(reverse,2000,Day+37620+1650-180,mid,29,-1);assert(reverse.useTrain(tt,back,2000));
    auto early=reverse.progress(tt,2000);assert(early.phase==Phase::Between && early.toward==8503000 && early.seconds==-180);
    auto reverseLine=line(strip,reverse,tt,2000);assert(reverseLine.find("IC3 566  > Z")==0 && reverseLine.find("~3m early")!=std::string::npos);
    assert(plan.at({Day+37620+1650,mid,-1}).seconds==0);
    assert(plan.at({Day+37620+1650,mid,1}).phase==Phase::Unknown);
    assert(plan.at({Day+37620+1650,mid,-1,8503000}).phase==Phase::Unknown); // station-only spatial gate
    auto due=plan.at({Day+40920+181,mid,-1});assert(due.lower==181 && due.seconds==1831);
    std::printf("IC3 765: 55 min / 90.493 km. Midway +120 s; after a signal stop +300 s; after recovery +180 s. Zürich departure stays +120 s. Reverse IC3 566: -180 s.\n");
}
static void automaticJourneys(Replay& sim,const std::string& folder){
    const auto& tt=sim.tt;RideSession early;int identified=-1;
    auto tick=[](int t){return uint32_t(1000*(t+18));}; // real 05:12 departure; synthetic two-minute delay
    for(int t=-17;t<=65;++t){
        sim.fix(early,tick(t),Day+18720+120+t,std::max(0,t)*23.f,t<0?0:23);
        if(early.service.run>=0 && identified<0)identified=t;
        if(t<20)assert(early.reference().run<0);
    }
    assert(early.selected.run<0 && identified==20 && !early.service.confirmed && early.events.n==1);
    assert(!std::strcmp(tt.label(early.reference().run),"IR35 2351") && early.progress(tt,tick(65)).phase==Phase::Between);
    std::printf("IR35 2351 automatically identified %d seconds / %d m after departure (one station).\n",identified,23*identified);
    render(sim,folder,"auto-train",[&](auto& c){badge::drawTrip(c,early,tt,tick(65),badge::Notice::None);});
    RideSession mid;for(int t=0;t<=20;++t)sim.fix(mid,tick(t),Day+18720+220+t,2300+t*23.f,23);
    Event e;int sec;assert(mid.reference().run>=0 && !mid.events.n && !mid.lastComparison(tt,e,sec));
    assert(!std::strcmp(tt.label(mid.reference().run),"IR35 2351"));
    RideSession ir;int got=-1;
    for(int t=-17;t<=600;++t){
        constexpr int dwell=83,dep=540;float pos,speed;
        if(t<0){pos=speed=0;}
        else if(t<dep-dwell){speed=12048.f/(dep-dwell);pos=speed*t;}
        else if(t<dep){pos=12048;speed=0;}
        else{speed=20;pos=12048+(t-dep)*speed;}
        sim.fix(ir,tick(t),Day+36900+t,pos,speed);
        if(ir.service.run>=0 && got<0)got=t;
    }
    std::printf("IR35 2363 first match %d seconds after Zürich / %d seconds after leaving Thalwil.\n",got,got-540);
    assert(got>=540 && got<580 && ir.service.confirmed && ir.selected.run<0);
    assert(!std::strcmp(tt.label(ir.service.run),"IR35 2363") && ir.meter.visits[1].observed_ms()==83000);
    badge::TripStrip strip;auto row=line(strip,ir,tt,ir.lastAt);
    assert(row.find("IR35 2363  > W\xe4" "denswil  10:30  ~")==0);
}
static void overnight(){
    // One run on the previous service day; its 23:50 first call and >24:00 calls span midnight.
    std::vector<uint8_t> b{'R','D','T','1'};auto put=[&](uint64_t x,unsigned n){for(unsigned j=0;j<n;++j)b.push_back(uint8_t(x>>(j*8)));};
    put(0,4);put(Day,4);put(Day+86400,4);put(9821,8);for(unsigned n:{2,3,1,3,8})put(n,2);
    put(Day-86400,4);put(20261209,4);put(Day,4);put(20261210,4);
    for(unsigned i=0;i<3;++i){put(11+i,4);put(10000*i,4);put(10000*i,4);put(0,4);put(2*i,2);}
    put(1,4);put(85800,4);put(0,2);put(6,2);put(3,1);size_t start=b.size();
    unsigned times[][2]={{0,0},{540,720},{1920,1980}};
    for(int i=0;i<3;++i){put(i,1);put(0,1);put(times[i][0],2);put(times[i][1],2);}
    for(char c:{'A','\0','B','\0','C','\0','T','\0'})b.push_back(c);
    auto crc=[&]{uint32_t v=record_crc(b.data()+8,b.size()-8);for(int i=0;i<4;++i)b[4+i]=uint8_t(v>>(8*i));};
    crc();Timetable tt;assert(tt.load(b.data(),b.size()));Position p{Day+840,10000+LegSpeed::scheduled(10000,1200).at(600).metres,1};
    auto k=named(tt,p,"T");assert(k.date==20261209);auto plan=tt.plan(k);auto at=plan.at(p);
    // B departs 2 min past midnight and C is due at 22 past. B's three-minute dwell stays out of the running time.
    assert(at.seconds==120 && at.lower==-480 && at.upper==720 && at.toward==13);
    assert(at.hereClock==86400+720 && at.nextClock==86400+1320);
    assert(tt.plan({k.run,20261210}).at(p).phase==Phase::Unknown && !tt.match({},{},{tt.until,p.chain,1}).n);
    assert(plan.at({p.utc,10100,1}).phase==Phase::Platform && plan.at({p.utc,22000,1}).phase==Phase::Unknown);
    assert(plan.at({p.utc,5000,1},1).phase==Phase::Unknown);
    b[start+7]=1;crc();assert(tt.load(b.data(),b.size()));assert(tt.plan(k).at(p).phase==Phase::Unknown);
    b[start+7]=2;crc();assert(tt.load(b.data(),b.size()));
    p.chain=10000+tt.plan(k).profile(1).at(600).metres;assert(tt.plan(k).at(p).seconds==120); // exact non-passenger point
    RideSession s;s.started=true;s.lastUtc=p.utc;s.lastAt=1000;s.position=p;s.selected=k;badge::TripStrip strip;
    assert(line(strip,s,tt,1000)=="T  > C  24:22  ~2m late");
    // Selecting a service without GPS used to switch to raw seconds
    // when the first satellite observations updated the estimate.
    RideSession manual;manual.selected=k;
    auto check=[&](int seconds,const char* want){
        Forecast f{};f.ok=true;f.next=2;f.delay=seconds;
        char a[66],b[66];badge::TripStrip cold,live;
        cold.format(a,manual,tt,1000,&f);live.format(b,s,tt,1000,&f);
        assert(!strcmp(a,b) && std::string(a)=="T  > C  24:22  "+std::string(want));
        assert(strlen(a)<=63);
    };
    check(2057,"~34m late");check(29,"~on time");check(-29,"~on time");check(-30,"~1m early");
    check(3569,"~59m late");check(3570,"~1h 00m late");check(-3765,"~1h 03m early");
    s.position.chain=5000;assert(line(strip,s,tt,1000).find("T  > C  24:22")==0); // skip the passing point
    s.lastUtc=s.position.utc=uint32_t(plan.arr(2))+60;s.position.chain=20000;s.events.add({13,s.lastUtc,false});
    assert(line(strip,s,tt,1000)=="T  at C  24:22  last 1m late");
    b[start+18-4]=uint8_t(720);b[start+18-3]=uint8_t(720>>8);crc();assert(tt.load(b.data(),b.size()));
    assert(tt.plan(k).at(p).phase==Phase::Unknown); // zero scheduled running time
    TrainList list;for(int j=25;j>=0;--j)list.offer({{j,20261209},1,j},{});
    assert(list.n==TrainList::Limit && list.items[0].key.run==0 && list.items[list.n-1].rank==15);
}
// Compare the spatial/time index with exhaustive enumeration, including midnight and both feed editions.
static void indexOracle(const Timetable& tt,badge::Part data){
    using Id=std::pair<int,uint32_t>;unsigned nr=u16(data.p+28),nd=u16(data.p+24),tested=0;
    for(uint32_t utc:{Day+300,Day+18720,Day+36900,Day+3*86400+60,tt.until-1}){
        for(float chain:{0.f,316.f,11900.f,27000.f,94000.f,116420.f})for(int dir:{-1,0,1}){
            Position p{utc,chain,dir};std::set<Id> want,got;
            for(unsigned d=0;d<nd;++d){auto day=data.p+34+8*d;auto date=u32(day+4);
                if(int64_t(utc)-u32(day)<-900 || int64_t(utc)-u32(day)>172800+65535+5400)continue;
                for(unsigned r=0;r<nr;++r){
                    auto q=tt.plan({int(r),date});auto at=q.at(p,0,true);if(at.phase==Phase::Unknown)continue;
                    if(at.phase==Phase::Platform?(at.seconds>=-900 && at.seconds<=5400):(at.lower<=5400 && at.upper>=-900))want.emplace(r,date);
                }
            }
            TrainList::Item after;
            while(true){auto page=tt.match({},{},p,{},after);
                assert(page.total==want.size() && page.skipped==got.size());
                for(unsigned i=0;i<page.n;++i){auto k=page.items[i].key;assert(got.emplace(k.run,k.date).second);}
                if(!page.more())break;
                assert(page.n==TrainList::Limit);after=page.items[page.n-1];
            }
            assert(want==got);++tested;
        }
    }
    std::printf("Index equals exhaustive service-day search on %u Swiss queries.\n",tested);
}
int main(int argc,char** argv){badge::Book book;assert(book.begin());auto data=book.diagnostic("SCHD");Timetable tt;assert(tt.load(data.p,data.len));
    std::printf("Lookup index %zu bytes; session %zu bytes.\n",tt.indexBytes(),sizeof(RideSession));
    Replay sim{book,tt,book.diagnostic("PATH")};gapRide(sim);fastTrain(sim,argc>1?argv[1]:"");automaticJourneys(sim,argc>1?argv[1]:"");overnight();indexOracle(tt,data);}
