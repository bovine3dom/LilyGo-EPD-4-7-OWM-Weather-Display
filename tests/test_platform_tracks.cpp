// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/swiss_map.h"
#include "../firmware/atlas_pro/src/field_trips.h"
#include "../firmware/atlas_pro/src/rail_display.h"
#include "../firmware/atlas_pro/src/rail_ribbon.h"
#include "portrait_preview.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

using namespace ridebook;
using namespace badge;
static std::vector<uint8_t> file(std::string dir,const char* name){
    std::ifstream f(dir+"/"+name,std::ios::binary);assert(f);
    return {std::istreambuf_iterator<char>(f),{}};
}

static void platformMap(const char* app,const char* output,Book& book,const FieldTrips& fields,int line,
                        const Timetable& tt,RunPlan q,const MapEstimate& m,const PositionDensity& d){
    auto rail=file(app,"swiss.bin"),scenery=file(app,"scenic.bin"),water=file(app,"lakes.bin");
    SwissGraph g;assert(g.begin(rail.data(),rail.size()) && g.beginScenery(scenery.data(),scenery.size()));
    LakeShapes lakes;assert(lakes.open(water.data(),water.size()));
    std::vector<uint8_t> clean(field::Plane),layer(field::Plane),frame(field::Plane);
    CardInk c{clean.data(),{}};const char* font[]={"FONT","F024","F032"},*ext[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;++i)c.faces[i]={book.diagnostic(font[i]).p,book.diagnostic(ext[i]).p};
    for(unsigned i=0;i<=24;++i){
        auto page=followPage(m.pose,m.pose.p,false,nullptr);
        bool manual=i>0;
        if(manual){
            float angle=(i-1)*.78539816f;
            page.x=int(m.pose.p.x);page.y=int(m.pose.p.y);page.scale=i<=8?.85f:i<=16?4.f:40.f;
            page.ux=sinf(angle);page.uy=cosf(angle);
        }
        LabelFrames names;ServiceLabels service{&tt,q,1};service.protect=&names;
        service.marker=markerBox(page,m.pose.p);
        auto map=drawSwiss(g,c,page,manual,false,nullptr,&lakes,nullptr,service);
        assert(map.calls && map.lines && !names.touches(markerBox(page,m.pose.p,10)));
        unsigned strokes=drawRibbon(layer.data(),c.fb,page,names,manual,MapRows-TripRows,d,fields.length(line),
            [&](float s){return fields.pose(line,s,1,0,field::Coasting);});
        assert(strokes==3);
        auto uv=page.pixel(m.pose.p);
        field::Marker tip(layer.data(),frame.data(),MapRows-TripRows,540);
        tip.move(lroundf(uv.y),539-lroundf(uv.x),-1,m.hollow());
        for(unsigned k=0;k<names.n;++k){
            auto r=names.rects[k];
            assert(r.x+r.w<=540 && r.y+r.h<=MapRows-TripRows);
            for(int x=r.x;x<r.x+r.w;++x)for(int y=r.y;y<r.y+r.h;++y){
                int j=(539-x)*field::Stride+y/8;assert(frame[j]==c.fb[j]);
            }
        }
        if(output && !manual)preview::save(frame.data(),output,"density-luzern");
        tip.move(-40,-40,0,true);assert(frame==layer);
    }
}
int main(int argc,char** argv){
    assert(argc==2 || argc==3);
    auto travel=file(argv[1],"travel.bin"),tracks=file(argv[1],"tracks.bin"),speeds=file(argv[1],"speeds.bin");
    Book book;assert(book.begin());Part path=book.diagnostic("PATH");
    FieldTrips fields;assert(fields.begin(travel.data(),travel.size()));
    auto crc=record_crc(travel.data(),travel.size());
    assert(!fields.loadTracks(tracks.data(),tracks.size()-9,crc,path));
    assert(!fields.loadTracks(tracks.data(),tracks.size(),crc^1,path));
    assert(!fields.loadTracks(tracks.data(),tracks.size(),crc,{path.p,path.len-12}));
    assert(fields.loadTracks(tracks.data(),tracks.size(),crc,path));
    assert(fields.loadLimits(speeds.data(),speeds.size(),crc,path));
    int line=-1;unsigned groups=0;
    for(int i=-1;i<int(fields.count());++i){
        auto table=fields.tracks(i);assert(table.valid());
        table.each([&](PlatformTracks t){
            ++groups;TrackLaw law(t,{});float total=0;
            for(unsigned k=0;k<t.count();++k){
                total+=law.probability(k);
                if(k){
                    auto a=t.point(k-1),b=t.point(k);
                    assert((b.east-a.east)*t.nx()+(b.north-a.north)*t.ny()>2);
                }
            }
            assert(fabsf(total-1)<.0001f);
        });
        if(std::string(fields.title(i))=="Engelberg")line=i;
    }
    Timetable tt;assert(line>=0 && fields.open(line,tt,nullptr,0));
    RunKey key;for(int j=0;*tt.label(j);++j)
        if(!std::strcmp(tt.label(j),"IRLEX 2968") && tt.plan({j,20261212}).n)key={j,20261212};
    auto q=tt.plan(key);assert(q.n && q.stop(0).id==8505000);
    StationHint hint;hint.key=key;hint.line=line;hint.end=q.n-1;hint.at=100;
    hint.utcMs=(q.dep(0)-15)*1000;hint.delay=DelayBand::choose(0);
    RideSession s;s.pin(key,hint);
    RailFusion bank;
    auto e=bank.at(tt,s,{},hint.at);auto d=bank.current(tt,s,{},hint.at);
    assert(d && d->n==1 && e.point.platform && e.nearby>.99f && d->atom(e.point.chain)>.99f);
    assert(e.trackCount==3 && !e.precise() && fabsf(e.trackProbability-1.f/3)<1e-5f);
    auto law=d->platforms(e.point.chain);auto t=law.tracks;
    assert(t.count()==3 && law.median()==1);
    auto a=t.point(0),b=t.point(1);
    // Only the transverse component informs platform identity.
    TrackLaw near(t,{a.east,a.north,t.chain(),3});
    assert(near.probability(0)>near.probability(2) && near.probability(0)<.9f);
    TrackLaw along(t,{a.east+100*t.ny(),a.north-100*t.nx(),t.chain(),3});
    assert(fabsf(along.probability(0)-near.probability(0))<.001f);
    TrackLaw previous(t,{a.east,a.north,t.chain()+500,3});
    assert(previous.probability(0)==previous.probability(2));
    MapEstimate m;auto pose=[&](float x,int dir,float v,field::State state){return fields.pose(line,x,dir,v,state);};
    assert(m.service(e,d,true,false,true,pose) && m.hollow() && m.pose.p.x==b.east && m.pose.p.y==b.north);
    platformMap(argv[1],argc==3?argv[2]:nullptr,book,fields,line,tt,q,m,*d);
    std::vector<uint8_t> clean(field::Plane),buf(field::Plane+32,0xfa);
    auto dst=buf.data()+16;
    for(float scale:{1.f,4.f,40.f}){
        Page page{int32_t(b.east),int32_t(b.north),scale,0,1,0,1,0,0};
        unsigned strokes=drawRibbon(dst,clean.data(),page,{},true,MapRows-TripRows,*d,fields.length(line),
            [&](float x){return pose(x,1,0,field::Coasting);});
        assert(strokes==3);
        for(unsigned k=0;k<t.count();++k){
            auto pt=t.point(k);auto v=page.pixel({pt.east,pt.north});bool ink=false;
            for(int x=lroundf(v.x)-1;x<=lroundf(v.x)+1;++x)for(int y=lroundf(v.y)-1;y<=lroundf(v.y)+1;++y)
                ink|=(dst[(539-x)*field::Stride+y/8]&(128>>(y%8)))!=0;
            assert(ink);
        }
        for(unsigned k=0;k<16;++k)assert(buf[k]==0xfa && dst[field::Plane+k]==0xfa);
    }
    auto departed=bank.at(tt,s,{},hint.at+220000);
    assert(departed.point.ok && !departed.point.platform && !departed.trackCount);
    // Stand 95 m along a numbered track. The measured position should
    // survive, with all three rail choices on the same station slice.
    assert(!t.along(250).count() && !t.along(-90).count());
    auto shifted=t.along(95);assert(shifted.count()==3);
    auto observed=shifted.point(0);
    assert(hypotf(observed.east-a.east,observed.north-a.north)>94);
    RideSession actual;actual.pin(key,hint);
    for(unsigned j=0;j<5;++j){
        uint32_t tick=1000+j*1000;
        actual.fix(tt,tick,uint32_t(q.dep(0)-15+j),0,95,observed.east,observed.north,4);
        assert(actual.position.utc);
        TunnelAnchor anchor{actual.position,tick,0,0,0,4};
        anchor.crossFix={observed.east,observed.north,95,4};
        auto held=bank.at(tt,actual,anchor,tick);
        auto distribution=bank.current(tt,actual,anchor,tick);
        assert(distribution && held.point.platform && held.point.chain==95 && held.trackCount==3);
        assert(held.nearby>.99f && !held.precise());
        auto tracksHere=distribution->platforms(95);
        assert(tracksHere.probability(0)>tracksHere.probability(1));
        assert(tracksHere.probability(1)>tracksHere.probability(2) && tracksHere.probability(0)<.5f);
        assert(!distribution->atom(0) && distribution->atom(95)>.99f);
        assert(m.service(held,distribution,true,true,false,pose) && m.hollow());
        auto pt=shifted.point(tracksHere.median());
        assert(held.trackProbability==tracksHere.probability(tracksHere.median()));
        assert(m.pose.p.x==pt.east && m.pose.p.y==pt.north);
        Page page{int32_t(pt.east),int32_t(pt.north),1,0,1,0,1,0,0};
        unsigned n=drawRibbon(dst,clean.data(),page,{},true,MapRows-TripRows,*distribution,fields.length(line),
            [&](float x){return pose(x,1,0,field::Coasting);});
        assert(n==3);
    }
    std::printf("%u station cross-sections; Luzern IRLEX 2968: 1 pinned run, 3 tracks, p25 %.3f, selected rail %.3f.\n",
        groups,e.nearby,e.trackProbability);
}
