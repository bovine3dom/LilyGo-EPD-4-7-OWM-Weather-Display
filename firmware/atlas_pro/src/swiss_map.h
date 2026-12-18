// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "map_sheet.h"
#include "swiss_graph.h"
#include "lake_shapes.h"

namespace badge {
template<class F> void mapNames(const SwissGraph& g,const Page& p,const LakeShapes* lakes,F label,const ServiceLabels& service={}){
    service.visit(label);
    bool water=false;auto names=[&](){if(lakes)lakes->labels(p,label);water=true;};
    g.labels([&](field::V a,unsigned k,unsigned rank,const uint8_t* s,unsigned n){if(k==2 && !water)names();label(a,k,rank,s,n);});if(!water)names();
}
using ExtraTrack=unsigned (*)(CardInk&,const Page&);
using ExtraScenery=CardScenery* (*)(const Page&);
inline SheetStats drawSwiss(const SwissGraph& g,CardInk& c,const Page& p,bool detached,bool fast=false,Terrain* dem=nullptr,LakeShapes* lakes=nullptr,CloseRelief* close=nullptr,const ServiceLabels& service={},ExtraTrack extra=nullptr,ExtraScenery scenery=nullptr){
    c.clear();SheetInk ink{c};SheetStats out{};
    if(!g.ready())return out;
    bool country=p.scale>=160;
    auto centre=field::V{float(p.x),float(p.y)};
    float rx=p.scale*(270*std::abs(p.uy)+MapRows*.5f*std::abs(p.ux)),ry=p.scale*(270*std::abs(p.ux)+MapRows*.5f*std::abs(p.uy));
    if(!fast && p.scale<=85 && dem && (dem->core.count() || dem->europe.active() || dem->openEurope))out.contours=drawGround(*dem,ink,p,rx,ry,out.tiles,close);
    if(!fast && !country && !out.tiles){
        int pitch=p.scale>=12?16:12;
        auto phase=[&](float a){return int(lroundf(a/p.scale));};
        int X=phase(p.x*p.uy-p.y*p.ux),Y=phase(-p.x*p.ux-p.y*p.uy);
        for(int y=0;y<MapRows;++y){
            auto a=worldAt(p,0,y);float dx=p.scale*p.uy,dy=-p.scale*p.ux;
            auto strokes=[&](int origin,int mod,int threshold){
                int first=(origin%mod+mod)%mod;
                for(int x=first;x<540;x+=mod)if(g.tone(a.x+x*dx,a.y+x*dy)>=threshold)ink.dot(x,y);
            };
            strokes(-X-Y-y,pitch,1);strokes(-X-Y-y+pitch/2,pitch,2);strokes(y-X+Y,12,3);
        }
    }
    bool polygons=false;
    if(!fast && lakes && lakes->count){
        WaterPattern water(p);polygons=lakes->fill(p,[&](int x,int y){ink.dot(x,y,water.black(x,y));})>0;
        lakes->visit(p,[&](auto point,unsigned k,unsigned n,const uint8_t*,unsigned){auto a=p.pixel(point(k));for(unsigned i=1;i<n;++i){auto b=p.pixel(point(k+i));ink.segment(a,b);a=b;++out.water;}},true);
    }
    g.sceneryLines(centre.x-rx,centre.y-ry,centre.x+rx,centre.y+ry,country,[&](field::V a,field::V b,unsigned kind){
        if(kind==3){if(!out.tiles && p.scale<=85){ink.segment(p.pixel(a),p.pixel(b),1,2);++out.contours;}}
        else if(kind==1 || !polygons){ink.segment(p.pixel(a),p.pixel(b),1,kind==1 && p.scale>=12);++out.water;}
    });
    CardScenery* overlay=nullptr;bool cardNames=false;
    if(!fast && scenery){
        bool named=false;g.labels([&](field::V a,unsigned k,unsigned,const uint8_t*,unsigned){if(!named && k<2){auto z=p.pixel(a);
            named=z.x>=4 && z.x<=535 && z.y>=4 && z.y<=MapRows-TripRows-7;}});
        if(!named || (!out.water && !polygons))overlay=scenery(p);
        if(overlay && !out.water && !polygons)out.water=overlay->paint(ink,p);
        cardNames=overlay && !named;
    }
    auto railPass=[&](bool casing){g.window(centre.x-rx,centre.y-ry,centre.x+rx,centre.y+ry,[&](int id){
        auto e=g.edge(id);if(p.scale>=15 && (e.flags&6))return;
        auto a=p.pixel(g.node(e.a)),b=p.pixel(g.node(e.b));
        if(casing)ink.segment(a,b,e.flags&6?3:7,0,false);
        else{ink.segment(a,b,country || (e.flags&6)?1:3,(e.flags&1) && p.scale<25);++out.lines;}
    });};
    if(!country && !fast)railPass(true);
    railPass(false);
    if(!fast && !out.lines && extra)out.lines=extra(c,p);
    if(!fast && p.scale<12)g.labels([&](field::V a,unsigned k,unsigned,const uint8_t*,unsigned){if(!k){auto u=p.pixel(a);
        if(u.x>=4 && u.x<536 && u.y>=4 && u.y<MapRows-TripRows-4)ink.station(int(lroundf(u.x)),int(lroundf(u.y)));}});
    if(!fast || service.plan.n || service.stops[0].name)sheetLabels([&](auto label){
        if(fast)service.visit(label);
        else if(cardNames){service.visit(label);overlay->labels(p,label);}
        else mapNames(g,p,polygons?lakes:nullptr,label,service);
    },c,p,detached,out,[&](unsigned,HitRect r,HitRect,const char*){if(service.protect)service.protect->add(r);},cardNames,service.marker,service.header);
    if(detached)ink.locator();
    scaleNorth(c,p);return out;
}
}
