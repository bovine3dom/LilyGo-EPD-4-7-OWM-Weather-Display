// SPDX-License-Identifier: GPL-3.0-only
// Replay the production estimator and map placer on the same dated IR26 run.
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../firmware/atlas_pro/src/swiss_map.h"
#include "../firmware/atlas_pro/src/rail_ribbon.h"
#include "../firmware/atlas_pro/src/fusion_log.h"
#include "../firmware/atlas_pro/src/ride_fix.h"
#include "../tools/ridebook/rail_radio.hpp"
#include "portrait_preview.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
using namespace ridebook;
using namespace badge;
static std::vector<uint8_t> bytes(const char* path){std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
static void integrals(){
    for(float speed:{0.f,3.f,15.f,80.f,NAN})for(float pace:{2.f,50.f,NAN}){
        LegSpeed v(25,speed,pace);
        for(float t:{.01f,3.f,29.9f,30.f,40.f,119.f,120.f,500.f}){
            auto p=v.at(t);assert(p.mps>=0 && fabsf(v.timeTo(p.metres)-t)<.003f);
            assert(fabsf((v.at(t+.05f).metres-v.at(t-.005f).metres)/.055f-p.mps)<.12f);
        }
        assert(v.at(v.first+v.second+1).mps==25);
    }
    for(bool launch:{false,true})for(bool brake:{false,true}){
        auto leg=LegSpeed::scheduled(12000,500,launch?0:19,brake?0:22);
        auto a=leg.at(0),b=leg.at(leg.duration);
        assert(fabsf(leg.duration-500)<.001f && a.metres==0 && b.metres==12000);
        assert(a.mps==(launch?0:19) && b.mps==(brake?0:22));
    }
}
static void history(){
    FusionLog log;std::vector<uint32_t> seen;auto publish=[&](auto& r){seen.push_back(r.ms);};
    FusionLog::Row r{UINT32_MAX-2000,1000,1,7,false,15,14,24,{true,2,.1f,1,.4f,-.5f}};
    log.add(r,publish);++r.ms;log.add(r,publish);assert(seen.size()==1);
    r.residual.paceZ=-4;log.add(r,publish);++r.ms;log.add(r,publish);assert(seen.size()==2);
    for(unsigned i=0;i<38;++i){r.age=12000;r.ms+=13000;log.add(r,publish);}
    std::vector<uint32_t> saved;log.each([&](auto& s){saved.push_back(s.ms);});
    assert(saved.size()==FusionLog::Limit && saved.back()==r.ms && saved[1]-saved[0]==13000);
}
static void traffic(Timetable& tt,RunKey key,const RunPlan& q,unsigned to){
    int dir=q.direction();auto leg=q.profile(to-1);
    auto at=leg.at(150);
    float x=q.stop(to-1).chain+dir*at.metres;
    uint32_t utc=q.dep(to-1)+150+1200,tick=UINT32_MAX-12345;
    RideSession s;s.pin(key);
    // The positions miss the track. Only the receiver speeds survive.
    for(unsigned i=16;i;--i)s.fix(tt,tick-i*1000,utc-i,3*3.6f,-1,0,0,40,0,false);
    assert(!s.position.utc && s.traffic.support(utc,3)>.9f);
    TrafficLaw slow,single,normal;
    slow.fit(s.traffic,utc,3,at.mps);single.fit({},utc,3,at.mps);normal.fit(s.traffic,utc,3,3);
    assert(slow.slow>single.slow && single.slow>normal.slow && normal.slow<.15f);
    assert(slow.held>0 && slow.held<slow.slow && slow.slow<1);
    assert(slow.phase(-2).brake && !slow.phase(0).brake && !slow.phase(4).seconds);
    assert(s.traffic.support(utc+180,3)==0);
    // A long wait and a release are possible from the same observation.
    RailFusion bank;
    TunnelAnchor a{{utc,x,dir,0,7,3},tick,0,0,3,7};
    auto start=bank.at(tt,s,a,tick),one=bank.at(tt,s,a,tick+60000);
    auto d=bank.current(tt,s,a,tick+60000);
    assert(start.point.ok && start.point.speed==3 && fabsf(start.point.chain-x)<.1f);
    assert(d && d->n==1 && fabsf(d->median()-one.point.chain)<.01f);
    assert(d->probability(x-50,x+50)>.05f && d->probability(x-320,x+320)<.95f);
    assert(fabsf(one.point.chain-x-180*dir)<1 && one.point.speed==3 && one.point.delay>1200);
    // Test a mapped head in each direction without changing the train or the fixes.
    uint16_t code=2*lroundf((x+dir*126)/10)+(dir<0);
    uint8_t signal[2]={uint8_t(code),uint8_t(code>>8)};
    MotionNoise experiment;experiment.signals={signal,1};
    for(int reverse=0;reverse<2;++reverse){
        RailFusion withSignals(experiment);
        auto e=withSignals.at(tt,s,a,tick+60000);
        auto law=withSignals.current(tt,s,a,tick+60000);
        assert(e.point.ok && law && law->n==1);
        auto mass=law->probability(x-50,x+50);
        auto base=d->probability(x-50,x+50);
        assert(reverse?mass==base:mass>base+.05f);
        signal[0]^=1;
    }
    auto five=bank.at(tt,s,a,tick+300000);
    assert(five.point.speed>15 && five.point.delay>=one.point.delay-1 && !s.meter.visit_count);
    // The next measured cruise speed supersedes the earlier crawl.
    a.fix.chain+=300*dir;a.at+=70000;a.fix.utc+=70;a.mps=a.fix.mps=at.mps;
    auto clear=bank.at(tt,s,a,a.at+1000);
    assert(fabsf(clear.point.speed-at.mps)<1);
    s.changeLine();assert(s.traffic.support(utc,3)==0);
    // A noisy receiver two metres past a delayed intermediate stop.
    s.pin(key);uint32_t t=uint32_t(q.dep(to)+1200);
    float platform=q.stop(to).chain+2*dir;
    for(int i=20;i>=0;i-=2)s.traffic.observe(t-i,1.5f,4*(i%3),2);
    TunnelAnchor near{{t,platform,dir,0,16,1.1f},tick,0,0,1.1f,16};
    RailFusion late;
    auto stay=late.at(tt,s,near,tick+30000);
    auto law=late.current(tt,s,near,tick+30000);
    assert(stay.point.platform && stay.departure.waiting>.8f && stay.departure.waiting<1);
    assert(law && law->n==2 && law->atom(platform)>.4f && law->atom(platform)<1);
    assert(!late.at(tt,s,near,tick+420000).point.platform);
    near.mps=near.fix.mps=8;near.at+=1000;near.fix.utc++;
    assert(!late.at(tt,s,near,near.at).point.platform);
    std::printf("Signal replay: 60 s %.0f m, %.1f m/s; 300 s %.1f m/s; ETA +%d s.\n",
        fabsf(one.point.chain-x),one.point.speed,five.point.speed,five.point.delay);
}
// Decode the same run into card-style dated rows. Use the actual flash
// reader as a reference, including its synthetic dwell times and limits.
static void storageParity(Timetable& tt,RunKey key,const RunPlan& q,unsigned to,const RailPortals& map,int line,bool withTraffic=false){
    Timetable card;DatedCall calls[Timetable::MaxStations];
    assert(q.n<=Timetable::MaxStations);
    for(unsigned i=0;i<q.n;++i){
        card.anchors[i]=q.stop(i);
        calls[i]={uint32_t(q.publishedArr(i)),uint32_t(q.dep(i)),q.flags(i),tt.name(q.stop(i).id)};
    }
    assert(card.bind(key,tt.label(key.run),calls,q.n,4321,q.limits,tt.tracks));
    for(unsigned i=0;i<q.n;++i){
        auto r=card.plan(key);
        assert(r.publishedArr(i)==q.publishedArr(i) && r.arr(i)==q.arr(i) && r.dep(i)==q.dep(i));
    }
    assert(!card.plan({key.run,key.date+1}).n && !strcmp(card.label(key.run),tt.label(key.run)));
    RideSession a,b;a.pin(key);b.pin(key);
    uint8_t exposure[Timetable::MaxStations]={};
    exposure[to]=160;
    uint8_t timing[7*Timetable::MaxStations]={};
    timing[to*7]=240;timing[to*7+6]=240;
    MeetService fieldLoad{tt.tag,key,exposure,q.n-1,timing},cardLoad{card.tag,key,exposure,q.n-1,timing};
    MotionNoise fieldNoise,cardNoise;
    if(withTraffic){fieldNoise.meets=&fieldLoad;cardNoise.meets=&cardLoad;}
    RailFusion flash(fieldNoise),sd(cardNoise);TunnelAnchor x{},y{};
    std::vector<RailPortals::End> intervals;
    for(unsigned i=0;i<map.count(line);++i){auto s=map.span(line,i);intervals.push_back({s.hi,s.kind});}
    RailPortals directed;assert(directed.bind(intervals.data(),intervals.size()));
    RailRadio rf,radio;
    unsigned frames=0;bool running=false,stopped=false,resumed=false;
    auto compare=[&](uint32_t now){
        auto u=flash.query(tt,a,x,now),v=sd.query(card,b,y,now);
        assert(u.valid() && v.valid() && u.estimate.reports==v.estimate.reports);
        auto& f=u.estimate.point;auto& g=v.estimate.point;
        assert(f.chain==g.chain && f.speed==g.speed && f.delay==g.delay && f.platform==g.platform && f.next==g.next);
        assert(u.estimate.speedKnown==v.estimate.speedKnown && u.estimate.positionSpread==v.estimate.positionSpread);
        assert(u.estimate.clockSpread==v.estimate.clockSpread && u.estimate.speedSpread==v.estimate.speedSpread);
        auto& p=*u.density;auto& r=*v.density;
        assert(p.n==r.n && p.total==r.total && p.median()==f.chain && r.median()==g.chain);
        for(unsigned j=0;j<p.n;++j){
            auto& first=p.paths[j];auto& second=r.paths[j];
            assert(first.mass==second.mass && first.atStop==second.atStop && first.alternate==second.alternate);
            for(int i=0;i<=PositionDensity::N;++i)
                assert(first.x[i]==second.x[i] && first.law.at(i)==second.law.at(i));
        }
        running|=f.speed>1;
        stopped|=running && f.platform && f.speed==0;
        resumed|=stopped && f.speed>1;
        ++frames;
    };
    auto leg=q.profile(to-1);uint32_t tick=UINT32_MAX-12345;
    for(unsigned t=0;t<=60;++t){
        auto m=leg.at(t+90);float chain=q.stop(to-1).chain+q.direction()*m.metres;
        RideReading r{0,tick+1000*t,uint32_t(q.dep(to-1)+90+t+180),0,m.mps*3.6f,8,{0,0},{chain,q.direction(),0},true};
        auto measure=[&](const Timetable& table,RideSession& trip,TunnelAnchor& anchor){
            auto prior=anchor;r.record(table,trip,0,nullptr);anchorRide(anchor,r,table,trip,0,nullptr);
            serviceAnchor(anchor,prior,r,table.plan(key),r.loc);
        };
        measure(tt,a,x);measure(card,b,y);compare(r.tick);
    }
    // A long gap crosses a scheduled call and a wrap of the device timer.
    for(unsigned t=61;t<leg.duration+300;++t){
        uint32_t now=tick+t*1000;
        if(t%30==0){
            int seen=t<420?0:6;
            assert(rf.sample(now,line,1,8,seen,seen,0) && radio.sample(now,0,1,8,seen,seen,0));
            RailFusion::condition(tt,a,x,now,rf,map,fieldNoise);
            RailFusion::condition(card,b,y,now,radio,directed,cardNoise);
        }
        compare(now);
    }
    assert(b.joint.find(key) && b.joint.find(key)->reports>15);
    assert(stopped && resumed && !a.meter.visit_count && !b.meter.visit_count);
    printf("IR26 storage parity: %u frames, identical cells, mass, speed, delay and stops (%s).\n",frames,withTraffic?"simulated opposing traffic":q.limits?"limits":"control");
    calls[1].departure=calls[1].arrival-1;
    assert(!card.bind(key,"bad",calls,q.n,123) && !card.plan(key).n);
}
static void speeds(Timetable& tt,RunKey key,const RunPlan& q,unsigned to){
    unsigned from=to-1;int dir=q.stop(to).chain>q.stop(from).chain?1:-1;
    auto leg=q.profile(from);float mean=leg.goal;
    uint32_t tick=UINT32_MAX-12345,utc=uint32_t(q.dep(from)+145+180); // measured three minutes late
    float s=q.stop(from).chain+dir*leg.at(145).metres;
    // The last minute contained a sustained restriction AND an independent Doppler speed.
    TunnelAnchor a{{utc,s,dir,0},tick,0,0,8,7};Trail track;
    for(unsigned t=0;t<=60;++t)track.sample({utc-60+t,s-dir*(60-t)*8,dir,0},28.8f,tt.anchors,tt.stations);
    a.paceFrom=paceOrigin(track,a.fix);assert(fabsf(legPace(q,a)-8)<.01f);
    auto bad=a;bad.paceFrom.chain=q.stop(from).chain-dir*10;assert(!std::isfinite(legPace(q,bad)));
    track.interrupt();assert(!paceOrigin(track,a.fix).utc);
    RideSession ride;ride.started=true;ride.selected=key;ride.lastUtc=utc;
    // An older call says the train used to be much later. It cannot change the leg's cruising speed.
    ride.events.add({q.stop(from-1).id,uint32_t(q.dep(from-1)+420),true});
    RailFusion bank;auto at=[&](unsigned seconds){return bank.at(tt,ride,a,tick+seconds*1000);};
    auto start=at(0),shortGap=at(30),two=at(120),five=at(300);
    assert(start.point.ok && start.point.speed==8 && fabsf(start.positionSpread-7)<.01f);
    assert(shortGap.point.speed>8 && shortGap.point.speed<mean && fabsf(two.point.speed-mean)<.01f && five.point.speed==two.point.speed);
    for(float lag:{-1000.f,0.f,600.f}){auto test=forecast(q,a,tick+180000,lag,8);
        assert(test.ok && test.speed==mean && fabsf(test.chain-at(180).point.chain)<1);}
    auto missing=a;missing.mps=NAN;missing.paceFrom={};assert(forecast(q,missing,tick+2000).speed==mean);
    // Two hidden trajectories share precisely the same past. One clears the restriction 45 s
    // later, accelerates at 0.65 m/s², and runs. The other remains restricted all five minutes.
    float trueS=s,slowS=s,v=8;
    for(int t=1;t<=300;++t){if(t>45)v=std::min(mean,v+.65f);trueS+=dir*v;slowS+=dir*8;}
    auto early=innovation(five,trueS,7,dir,v),slow=innovation(five,slowS,7,dir,8);
    auto expectedSlow=innovation(start,s,7,dir,8);
    assert(early.ok && slow.ok && slow.along<-1000 && slow.speedZ<-2 && fabsf(early.speedZ)<.01f);
    assert(fabsf(expectedSlow.speedZ)<.01f && expectedSlow.paceZ<-2 && !innovation(five,s,7,-dir,8).ok);
    assert(!std::isfinite(innovation(five,s,7,dir,NAN).speedZ) && !ride.events.items[1].utc && ride.meter.visit_count==0);
    assert(fabsf(five.point.chain-trueS)<fabsf(s+dir*8*300-trueS));
    std::printf("IR26 withheld synthetic speed: entry %.0f, +30 s %.0f, +120 s %.0f, +300 s %.0f km/h. At +300 s: released error %.0f m; still restricted %.0f m, speed innovation %+.1f sigma.\n",
        start.point.speed*3.6f,shortGap.point.speed*3.6f,two.point.speed*3.6f,five.point.speed*3.6f,early.along,slow.along,slow.speedZ);
}
// Field cross-check: only the entry RF observation seeds the hypothetical portal anchor.
static void passage(Timetable& tt,RunKey key,const RunPlan& q,unsigned to,const RailPortals& map,int line){
    unsigned from=to-1;int dir=q.direction();auto leg=q.profile(from);uint32_t tick=UINT32_MAX-12345;
    // The independent EXIT RF transition on Dec 11 bounded the blackout duration at 571..591 s.
    RailPortals::Span bore{};for(unsigned i=0;i<map.count(line);++i){auto z=map.span(line,i);
        if(z.kind==RailPortals::Bore && z.lo>=std::min(q.stop(to).chain,q.stop(from).chain) && z.hi<=std::max(q.stop(to).chain,q.stop(from).chain) && z.hi-z.lo>bore.hi-bore.lo)bore=z;}
    assert(bore.hi-bore.lo>14000);TunnelAnchor portal{{uint32_t(q.dep(from)+50),dir>0?bore.lo:bore.hi,dir,0},tick,0,0,NAN};
    unsigned exit=0;for(;exit<700;++exit){auto f=forecast(q,portal,tick+exit*1000);assert(f.ok);
        if(dir*(f.chain-(dir>0?bore.hi:bore.lo))>=0)break;}
    // Compare the same withheld transition with and without the speed sheet.
    float length=bore.hi-bore.lo;
    unsigned linear=unsigned(ceilf(length*leg.duration/leg.span));
    RideSession test;test.started=true;test.selected=key;
    RailFusion model;
    auto crossing=[&](unsigned seconds){
        auto now=tick+seconds*1000;
        auto at=model.at(tt,test,portal,now);auto d=model.current(tt,test,portal,now);
        assert(at.point.ok && d && d->n==1);
        return dir>0?1-d->below(bore.hi):d->below(bore.lo,true);
    };
    float lo=crossing(571),hi=crossing(591);
    std::printf("Gotthard exit (%s): profile %u s, uniform %u s; recorded RF interval 571..591 s, predicted CDF %.3f..%.3f.\n",q.limits?"speed sheet":"control",exit,linear,lo,hi);
    assert(linear>=571 && linear<=591 && exit>=511 && exit<=651);
    assert(lo<hi && lo<.975f && hi>.025f);
}
static void labels(Book& book,const SwissGraph& g,Timetable& tt,RunKey k,const RunPlan& q,unsigned station,const char* dest,const std::filesystem::path& app){
    auto a=q.stop(station);const char* name=tt.name(a.id);assert(std::string(name)=="Airolo");
    RideSession rider;rider.service.guess=k;assert(sameRun(rider.displayTrain(),k) && rider.reference().run<0);
    std::vector<uint8_t> plane(field::Plane+32,0xad);CardInk ink{plane.data()+16,{}};
    const char* font[]={"FONT","F024","F032"},*ext[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;++i)ink.faces[i]={book.diagnostic(font[i]).p,book.diagnostic(ext[i]).p};
    for(bool chosen:{false,true})for(float scale:{4.f,40.f,515.f}){
        if(chosen)rider.selected=k;
        Page p{int(a.east),int(a.north),scale,.6f,.8f,0,0,0,0};
        ServiceLabels calls{&tt,tt.plan(rider.displayTrain()),nextMapCall(q,a.chain,int(station))};
        auto stats=drawSwiss(g,ink,p,true,false,nullptr,nullptr,nullptr,calls);assert(stats.calls);
        if(!chosen && scale==40){auto core=bytes((app/"terrain.bin").c_str()),shores=bytes((app/"lakes.bin").c_str()),fine=bytes((app/"close.bin").c_str());
            Terrain ground;LakeShapes lakes;CloseRelief close;
            assert(ground.core.open({core.data(),core.size(),nullptr}) && lakes.open(shores.data(),shores.size()) && close.open(fine.data(),fine.size()));
            auto detail=drawSwiss(g,ink,p,true,false,&ground,&lakes,&close,calls);assert(detail.calls && detail.tiles);
            std::vector<uint8_t> frame(field::Plane);field::Marker marker(ink.fb,frame.data(),MapRows-TripRows,540);
            marker.move(MapRows/2,539-270,-1,false);preview::save(frame.data(),dest,"ir26-priority");}
        auto gesture=drawSwiss(g,ink,p,true,true,nullptr,nullptr,nullptr,calls);assert(gesture.calls && gesture.names==gesture.calls);
        std::vector<HitRect> occ={{4,4,125,28},Locate};std::vector<std::string> seen;SheetStats placed;
        sheetLabels([&](auto f){calls.visit(f); // Collide ordinary marks and names with the next stop.
            f(field::V{a.east,a.north},2u,255u,(const uint8_t*)"Peak",4);mapNames(g,p,nullptr,f);},ink,p,true,placed,
            [&](unsigned kind,HitRect r,HitRect m,const char* text){if(seen.empty()){
                    assert(kind==ServiceStop && text==std::string(name));
                    assert(!overlaps(r,{270-16,MapRows/2-16,33,33}));}
                assert(r.x>=3 && r.x+r.w<=537 && r.y+r.h<=MapRows-TripRows-3);
                for(auto slot:{r,m})if(slot.w){for(auto b:occ)assert(!overlaps(b,slot));occ.push_back(slot);}
                seen.emplace_back(text);});
        assert(std::count(seen.begin(),seen.end(),name)==1 && std::count(seen.begin(),seen.end(),"Peak")==0);
        for(int i=0;i<16;++i)assert(plane[i]==0xad && plane[field::Plane+16+i]==0xad);
    }
    std::puts("Guessed and pinned IR26: Airolo takes the first slot at close, terrain and country scales; control and footer bounds clear.");
}
// Each field line has its own chainage. A train that reverses between
// lines must still leave the same physical stop on the same level.
static void turnback(FieldTrips& fields,const RailPortals& map){
    auto find=[&](const char* title){
        for(unsigned i=0;i<fields.count();++i)if(!strcmp(fields.title(i),title))return i;
        assert(false);return fields.count();
    };
    auto in=find("Giovi"),out=find("Ponente");
    FieldTrips::Table a,b;
    assert(fields.inspect(in,a,nullptr,0) && fields.inspect(out,b,nullptr,0));
    auto plan=[](Timetable& tt){
        int k=0;while(*tt.label(k) && strcmp(tt.label(k),"IC 641"))++k;
        assert(*tt.label(k));return tt.plan({k,20261213});
    };
    auto arrive=plan(a.tt),leave=plan(b.tt);
    assert(arrive.n>=2 && leave.n>=2);
    auto last=arrive.n-1;
    auto u=arrive.stop(last),v=leave.stop(0);
    assert(u.id==v.id && !strcmp(a.tt.name(u.id),"Genova Piazza Principe"));
    assert(arrive.arr(last)==leave.arr(0) && arrive.dep(last)==leave.dep(0));
    for(int d=0;d<=350;d+=10){
        float s=u.chain-d*arrive.direction(),t=v.chain+d*leave.direction();
        auto p=fields.pose(in,s,arrive.direction(),0,field::Coasting);
        auto q=fields.pose(out,t,leave.direction(),0,field::Coasting);
        assert(field::norm(p.p-q.p)<1 && field::dot(p.d,q.d)<-.99f);
        if(d<=160)assert(map.at(in,s).kind==RailPortals::Open && map.at(out,t).kind==RailPortals::Open);
    }
    puts("IC 641: Genova Piazza Principe has one platform approach for the arrival and departure.");
}
// The IC follows the existing direct line. A probability band can span
// the portal on both sides. Only its centre rail changes under cover.
static void tunnels(Book& book,const SwissGraph& g,FieldTrips& fields,const RailPortals& map,const char* dest){
    int line=-1;for(unsigned i=0;i<fields.count();++i)if(std::string(fields.title(i))=="Giovi")line=i;
    assert(line>=0);
    Timetable tt;assert(fields.open(line,tt,nullptr,0));
    int train=0;while(*tt.label(train) && strcmp(tt.label(train),"IC 641"))++train;
    auto q=tt.plan({train,20261213});
    unsigned leg=0;while(leg<q.n && strcmp(tt.name(q.stop(leg).id),"Voghera"))++leg;
    assert(leg+1<q.n && q.direction()==1);
    auto run=q.profile(leg);
    unsigned found=0;
    for(unsigned i=0;i<map.count(line);++i){
        auto t=map.span(line,i);
        if(t.kind!=RailPortals::Bore || t.lo<108000 || t.lo>115000)continue;
        float len=t.hi-t.lo;assert(len>700);
        printf("Giovi: %.0f..%.0f m, %.0f..%.0f s from scheduled departure at Voghera.\n",
               t.lo,t.hi,run.timeTo(t.lo-q.stop(leg).chain),run.timeTo(t.hi-q.stop(leg).chain));
        ++found;
    }
    assert(found==3);
    auto gate=map.at(line,113000);
    assert(gate.kind==RailPortals::Bore && gate.hi-gate.lo>700 && gate.hi-gate.lo<800);
    auto project=[&](float s){return fields.pose(line,s,1,25,field::Coasting);};
    auto centre=project(gate.lo);auto page=followPage(centre,project(gate.lo+250).p,false,nullptr);
    std::vector<uint8_t> clean(field::Plane),plain(field::Plane),ink(field::Plane),frame(field::Plane);
    CardInk c{clean.data(),{}};const char* font[]={"FONT","F024","F032"},*ext[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;++i)c.faces[i]={book.diagnostic(font[i]).p,book.diagnostic(ext[i]).p};
    for(float scale:{2.f,4.f}){
        page.scale=scale;page.x=lroundf(centre.p.x);page.y=lroundf(centre.p.y);
        LabelFrames labels;ServiceLabels service{&tt,q,int(leg+1)};service.protect=&labels;
        assert(drawSwiss(g,c,page,false,false,nullptr,nullptr,nullptr,service).lines);
        PositionDensity d;d.add({},gate.lo+150,525,1,false);
        MapAxes axes;axes.cover[0]=&map;axes.line=line;
        auto draw=[&](uint8_t* out,const MapAxes* paths){
            return drawRibbon(out,c.fb,page,labels,false,MapRows-TripRows,d,fields.length(line),project,paths);
        };
        auto strokes=draw(plain.data(),nullptr);
        assert(strokes>200 && draw(ink.data(),&axes)==strokes);
        int gaps=0,solid=0;
        for(int j=-195;j<195;++j){
            float s=gate.lo+j*scale;
            auto p=page.pixel(project(s).p);int x=lroundf(p.x),y=lroundf(p.y);
            if(x<0 || x>=540 || y<40 || y>=MapRows-TripRows-8)continue;
            int k=(539-x)*field::Stride+y/8,bit=128>>(y%8);
            if(!(plain[k]&bit))continue;
            if(map.at(line,s).kind==RailPortals::Bore){
                if(ink[k]&bit)++solid;else ++gaps;
            }else if(std::fabs(s-gate.lo)>10)assert(ink[k]&bit);
        }
        assert(gaps>20 && solid>40);
        for(unsigned j=0;j<labels.n;++j){
            auto r=labels.rects[j];
            for(int x=r.x;x<r.x+r.w;++x)for(int y=r.y;y<r.y+r.h;++y){
                int k=(539-x)*field::Stride+y/8;assert(clean[k]==ink[k]);
            }
        }
        if(scale==2)for(bool covered:{false,true}){
            field::Marker tip(covered?ink.data():plain.data(),frame.data(),MapRows-TripRows,540);
            auto train=project(d.median());auto xy=page.pixel(train.p);
            tip.move(lroundf(xy.y),539-lroundf(xy.x),field::headingFor(page.panelDir(train.d)),true);
            preview::save(frame.data(),dest,covered?"giovi-band":"giovi-solid");
        }
    }
}
int main(int argc,char** argv){assert(argc==5);integrals();history();Book book;assert(book.begin());
    auto travel=bytes(argv[1]),swiss=bytes(argv[2]),index=bytes(argv[3]);FieldTrips fields;SwissGraph graph;
    assert(fields.begin(travel.data(),travel.size()) && graph.begin(swiss.data(),swiss.size()));RailPortals portals;
    assert(portals.open(index.data(),index.size(),record_crc(travel.data(),travel.size()),record_crc(swiss.data(),swiss.size()),fields.count()));
    for(unsigned i=0;i<fields.count();++i)if(std::string(fields.title(i))=="Gotthard mountain"){
        Timetable tt;assert(fields.open(i,tt,nullptr,0));for(int j=0;*tt.label(j);++j)if(std::string(tt.label(j))=="IR26 2319"){
            RunKey key{j,20261211};auto q=tt.plan(key);for(unsigned n=2;n+1<q.n;++n)if(std::string(tt.name(q.stop(n).id))=="Airolo"){
                storageParity(tt,key,q,n,portals,i);traffic(tt,key,q,n);speeds(tt,key,q,n);passage(tt,key,q,n,portals,i);
                auto app=std::filesystem::path(argv[1]).parent_path();
                auto sheet=bytes((app/"speeds.bin").c_str());
                assert(fields.loadLimits(sheet.data(),sheet.size(),record_crc(travel.data(),travel.size()),book.diagnostic("PATH")));
                assert(fields.open(i,tt,nullptr,0));q=tt.plan(key);assert(q.limits);
                storageParity(tt,key,q,n,portals,i);passage(tt,key,q,n,portals,i);
                storageParity(tt,key,q,n,portals,i,true);
                labels(book,graph,tt,key,q,n,argv[4],app);
                turnback(fields,portals);tunnels(book,graph,fields,portals,argv[4]);return 0;}}}
    return 1;
}
