// SPDX-License-Identifier: GPL-3.0-only
// Check real timetable legs and both directed strips with the badge decoder.
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../firmware/atlas_pro/src/boarding.h"
#include "../firmware/atlas_pro/src/junction_picker.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <tuple>
#include <vector>

using namespace ridebook;
using namespace badge;
static std::vector<uint8_t> file(std::string dir,const char* name){
    std::ifstream f(dir+"/"+name,std::ios::binary);assert(f);
    return {std::istreambuf_iterator<char>(f),{}};
}

static void runningPriors(){
    // Both first paths can meet a ten-minute clock. Prefer 72 km/h to
    // 144 km/h weakly. A 36 km/h path needs more than sixteen minutes.
    Anchor stops[]={{1,0,0,0},{2,10000,0,0}};
    uint8_t bytes[]={0,0,0,0,0,0,1,0,88,2,88,2};
    RunPlan q{bytes,stops,2,20000};
    auto cost=[&](uint16_t limit){
        SpeedStrip::Span span{10000,limit,limit};
        SpeedStrip::Knot a[4];LineLimits sheet;
        assert(sheet.forward.build(reinterpret_cast<const uint8_t*>(&span),1,false,a));
        q.limits=&sheet;float value=q.routeCost(0);
        auto control=q;control.limits=nullptr;
        for(unsigned n:{0u,8u}){
            Trail path;path.n=n;
            for(unsigned k=0;k<n;++k)path.points[k]={19900+k*10,0,1,1};
            DelayState tagged,plain;
            tagged.fit(q,{},path,{20000,0,1,1});plain.fit(control,{},path,{20000,0,1,1});
            assert(fabsf(plain.logEvidence-tagged.logEvidence-value)<.0001f);
        }
        q.limits=nullptr;return value;
    };
    float slow=cost(72),fast=cost(144),late=cost(36);
    assert(slow<fast && fast-slow<.5f && late>fast+2 && late<4 && cost(0)==0);
}
static void sharedDeparture(FieldTrips& fields,Book& book,const std::vector<uint8_t>& year,
                            const std::vector<uint8_t>& points,unsigned departure){
    StationPlaces places;assert(places.begin(points.data(),points.size()));
    // Start from the wrong table. Identical platform observations give
    // the same delay evidence on both alignments.
    int local=-1;
    for(unsigned i=0;i<fields.count();++i)if(std::string(fields.title(i))=="Mittelland local")local=i;
    Timetable tt;assert(local>=0 && fields.open(local,tt,nullptr,0));
    JunctionLog log;log.places=&places;
    auto stop=log.stop(tt,8500218);assert(stop);
    log.add({departure,1234,{stop->east,stop->north},{},0,7,stop->id});
    PickerEnds ends;auto part=book.serviceEnds();assert(ends.open(part.p,part.len));
    unsigned sheet=0,found=0;JunctionPicker picker;RideSession ride;
    picker.update(fields,book,year.data(),year.size(),ends,log,tt,ride,1234,sheet,true);
    auto check=[&](int line,RunKey key){
        FieldTrips::Table candidate;
        assert(line!=local && fields.inspect(line,candidate,year.data(),year.size()));
        auto plan=candidate.tt.plan(key);assert(plan.n);
        for(unsigned j=0;j+1<plan.n;++j)if(plan.stop(j).id==8500218){
            assert(plan.stop(j+1).id==8507000 && plan.dep(j)==departure && plan.profile(j).duration<=1560.1f);
            return;
        }
        assert(false);
    };
    for(unsigned i=0;i<picker.list.total;++i){
        auto r=picker.row(i);
        if(!std::strcmp(r->name,"IC1 704")){check(r->train.line,r->train.key);++found;}
    }
    assert(picker.complete && found==1);
    boarding::Directory menu(fields,places);
    uint16_t ids[boarding::Count];assert(menu.search("olten",false,ids));auto from=ids[0];
    assert(menu.search("bern",false,ids));auto to=ids[0];
    menu.scan(year.data(),year.size(),from,to,departure);
    found=0;
    for(unsigned i=0;i<menu.n;++i){auto& row=menu.rows[i];
        if(!std::strcmp(row.train,"IC1 704")){check(row.line,row.key);++found;}}
    assert(menu.complete && found==1);
}
int main(int argc,char** argv){
    runningPriors();
    assert(argc==2);
    auto travel=file(argv[1],"travel.bin"),year=file(argv[1],"year.bin"),data=file(argv[1],"speeds.bin");
    Book book;assert(book.begin());Part path=book.diagnostic("PATH");
    FieldTrips fields;assert(fields.begin(travel.data(),travel.size()));
    auto crc=record_crc(travel.data(),travel.size());
    assert(!fields.loadLimits(data.data(),data.size()-16,crc,path));
    assert(!fields.loadLimits(data.data(),data.size(),crc^1,path));
    assert(!fields.loadLimits(data.data(),data.size(),crc,{path.p,path.len-12}));
    assert(!fields.limits(0) && !fields.limits(-1));
    assert(fields.loadLimits(data.data(),data.size(),crc,path));
    int legs=0,affected=0,tight=0,late=0,reverse=0;float worst=0;
    float fast=0,local=0;int64_t departure=0;
    for(int i=-1;i<int(fields.count());++i){
        Timetable tt;assert(fields.open(i,tt,year.data(),year.size()));
        assert(tt.limits && tt.limits==fields.limits(i));
        for(auto strip:{&tt.limits->forward,&tt.limits->back}){
            for(unsigned k=1;k<strip->count;++k){
                auto a=strip->points[k-1],b=strip->points[k];
                float dx=b.x-a.x,dv=b.v2-a.v2;
                assert(dx>0 && a.v2>0 && b.v2>0);
                assert(dv<=2*TrainRates::Power*dx+.06f && dv>=-2*TrainRates::Brake*dx-.06f);
            }
        }
        std::set<std::tuple<float,float,int,float,float>> seen;
        for(int run=0;*tt.label(run);++run)for(unsigned day:{20261212u,20261213u}){
            auto q=tt.plan({run,day});if(!q.n)continue;
            assert(q.limits==tt.limits);
            for(unsigned j=0;j+1<q.n;++j){
                int seconds=q.arr(j+1)-q.dep(j);
                if(seconds<=0 || (q.flags(j)|q.flags(j+1))&1)continue;
                // The same published run appears on two different paths.
                // Keep the published time fixed and test the route constraint.
                if(day==20261212 && std::string(tt.label(run))=="IC1 704" &&
                   q.stop(j).id==8500218 && q.stop(j+1).id==8507000){
                    assert(seconds==1560 && (!departure || departure==q.dep(j)));
                    departure=q.dep(j);
                    if(std::string(fields.title(i))=="Mittelland fast")fast=q.profile(j).duration;
                    if(std::string(fields.title(i))=="Mittelland local")local=q.profile(j,3).duration;
                }
                float from=q.stop(j).chain,to=q.stop(j+1).chain;
                if(!seen.emplace(from,to,seconds,q.passageSpeed(j,1),q.passageSpeed(j+1,1)).second)continue;
                int dir=q.direction();auto p=q.profile(j);
                auto plain=q;plain.limits=nullptr;auto base=plain.profile(j);
                assert(p.duration>=seconds-.2f && std::isfinite(p.duration));
                ++legs;reverse+=dir<0;
                if(p.duration>seconds+1)++tight;
                if(p.duration>base.duration+1)++late;
                float diff=0;
                for(int k=0;k<=40;++k){
                    float t=p.duration*k/40;auto at=p.at(t);
                    float speed=q.ceiling(from+dir*at.metres);
                    assert(at.mps>=0 && at.mps<=speed+.04f);
                    if(at.mps>1)assert(fabsf(p.timeTo(at.metres)-t)<.08f);
                    diff=std::max(diff,fabsf(at.metres-base.at(t).metres));
                }
                if(diff>10)++affected;
                worst=std::max(worst,diff);
            }
        }
        assert(!seen.empty());
    }
    assert(reverse && affected && late);
    sharedDeparture(fields,book,year,file(argv[1],"places.bin"),departure);
    assert(fabsf(fast-1560)<.1f && local>fast+300);
    std::printf("IC1 704 Olten to Bern: fast %.0f s on a 1560 s schedule; fastest local %.0f s.\n",fast,local);
    std::printf("Speed sheet: %u lines, %d distinct legs (%d reverse); %d change by >10 m; "
                "%d exceed scheduled time by >1 s, %d exceed the old profile by >1 s; largest change %.0f m.\n",
                fields.count()+1,legs,reverse,affected,tight,late,worst);
}
