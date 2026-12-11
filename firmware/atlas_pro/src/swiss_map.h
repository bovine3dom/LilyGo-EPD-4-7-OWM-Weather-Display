// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "swiss_graph.h"
#include "map_camera.h"
#include "trip_screens.h"

namespace badge {
struct SheetInk {
    CardInk& c;
    void dot(int x,int y,bool black=true){
        if(unsigned(x)>=540 || unsigned(y)>=MapRows)return;
        auto& byte=c.fb[(539-x)*field::Stride+y/8];auto bit=uint8_t(128>>(y%8));
        if(black)byte|=bit;else byte&=~bit;
    }
    void white(int x,int y,int w,int h){
        for(int i=x;i<x+w;++i)for(int j=y;j<y+h;++j)dot(i,j,false);
    }
    void segment(field::V a,field::V b,int width=1,bool dash=false){
        float dx=b.x-a.x,dy=b.y-a.y,lo=0,hi=1;
        auto bound=[&](float v,float room){
            if(v==0)return room>=0;
            float t=room/v;if(v<0)lo=std::max(lo,t);else hi=std::min(hi,t);return lo<=hi;
        };
        if(!bound(-dx,a.x+2) || !bound(dx,541-a.x) || !bound(-dy,a.y+2) || !bound(dy,MapRows+1-a.y))return;
        int x=int(lroundf(a.x+lo*dx)),y=int(lroundf(a.y+lo*dy)),x1=int(lroundf(a.x+hi*dx)),y1=int(lroundf(a.y+hi*dy));
        int ax=std::abs(x1-x),sx=x<x1?1:-1,ay=-std::abs(y1-y),sy=y<y1?1:-1,err=ax+ay;
        for(int step=0;;++step){
            if(!dash || step%12<8){dot(x,y);if(width>1){dot(x+1,y);dot(x,y+1);}if(width>2){dot(x-1,y);dot(x,y-1);}}
            if(x==x1 && y==y1)break;
            int e=2*err;if(e>=ay){err+=ay;x+=sx;}if(e<=ax){err+=ax;y+=sy;}
        }
    }
    void locator(){
        white(Locate.x,Locate.y,Locate.w,Locate.h);
        // A location fix: centre dot, sight ring and four cardinal ticks. Hit area stays 60 x 60.
        int x=Locate.x+Locate.w/2,y=Locate.y+Locate.h/2;
        for(int j=-23;j<=23;++j)for(int i=-23;i<=23;++i){
            int d=i*i+j*j;
            if(d<=25 || (d>=13*13 && d<=16*16) ||
               (std::abs(i)<=1 && std::abs(j)>=15) || (std::abs(j)<=1 && std::abs(i)>=15))dot(x+i,y+j);
        }
    }
};
inline void scaleNorth(CardInk& c,const Page& p){
    int bar=1;for(int n:{2,5,10,20,50,100,200,500,1000,2000,5000,10000,20000,50000,100000})if(n<=p.scale*77)bar=n;
    int width=std::max(1,int(lroundf(bar/p.scale)));char label[16];
    if(bar>=1000)std::snprintf(label,sizeof(label),"%d km",bar/1000);else std::snprintf(label,sizeof(label),"%d m",bar);
    c.box(0,MapRows,540,1);c.box(8,StatusY+7,width,2);c.box(8,StatusY+3,2,9);c.box(7+width,StatusY+3,2,9);
    c.text(15+width,StatusY,16,label,StatusX-2);c.text(516,StatusY,16,"N",536);
    int x=497,y=StatusY+8;float u=-p.ux,v=-p.uy;
    for(int i=-9;i<=9;++i){int a=x+int(lroundf(u*i)),b=y+int(lroundf(v*i));c.box(a,b,2,2);
        if(i>=2){int half=(10-i)/2;for(int j=-half;j<=half;++j)c.box(a+int(lroundf(-v*j)),b+int(lroundf(u*j)),1,1);}}
}
struct SheetStats {unsigned lines=0,names=0;};
inline SheetStats drawSwiss(const SwissGraph& g,CardInk& c,const Page& p,bool detached,bool fast=false){
    c.clear();SheetInk ink{c};SheetStats out{};
    if(!g.ready())return out;
    bool country=p.scale>=160;
    // Sample only the pixels that can carry a hatch stroke.
    if(!fast && !country){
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
    auto centre=field::V{float(p.x),float(p.y)};
    float rx=p.scale*(270*std::abs(p.uy)+MapRows*.5f*std::abs(p.ux));
    float ry=p.scale*(270*std::abs(p.ux)+MapRows*.5f*std::abs(p.uy));
    g.window(centre.x-rx,centre.y-ry,centre.x+rx,centre.y+ry,[&](int id){
        auto e=g.edge(id);if(p.scale>=15 && (e.flags&6))return;
        auto a=p.pixel(g.node(e.a)),b=p.pixel(g.node(e.b));
        ink.segment(a,b,country || (e.flags&6)?1:p.scale>12?2:3,(e.flags&1) && p.scale<25);++out.lines;
    });
    if(!fast){
        HitRect occupied[65];const uint8_t* shown[64]{};uint8_t lengths[64]{};unsigned used=0;occupied[used++]={4,4,125,28};
        if(detached)occupied[used++]=Locate;
        constexpr int safe=MapRows-TripRows-3;
        auto clear=[&](HitRect r){
            if(r.x<3 || r.y<3 || r.x+r.w>537 || r.y+r.h>safe || used>=64)return false;
            for(unsigned i=0;i<used;++i){auto b=occupied[i];
                if(r.x<b.x+b.w && b.x<r.x+r.w && r.y<b.y+b.h && b.y<r.y+r.h)return false;}
            return true;
        };
        g.labels([&](field::V a,unsigned kind,unsigned rank,const uint8_t* s,unsigned n){
            if((country && (kind!=1 || rank<201)) || (kind==2 && (p.scale<8 || p.scale>100)) ||
               (p.scale>22 && kind==1 && rank<163))return;
            if(!country && p.scale>=12 && out.names>=23)return;
            for(unsigned i=0;i<out.names;++i)if(lengths[i]==n && !memcmp(shown[i],s,n))return;
            auto uv=p.pixel(a);if(uv.x<4 || uv.x>535 || uv.y<4 || uv.y>safe-4)return;
            int x=int(lroundf(uv.x)),y=int(lroundf(uv.y)),w=8*int(n)+4;
            if(!kind && p.scale<65){ink.white(x-3,y-3,7,7);c.box(x-2,y-2,5,5);}
            const HitRect spots[]={{x+7,y-10,w,20},{x-7-w,y-10,w,20},{x-w/2,y-25,w,20},{x-w/2,y+5,w,20}};
            for(auto r:spots)if(clear(r)){
                shown[out.names]=s;lengths[out.names]=n;
                occupied[used++]=p.scale>=12?HitRect{r.x-4,r.y-7,r.w+8,r.h+14}:r;ink.white(r.x,r.y,r.w,r.h);char name[40];memcpy(name,s,n);name[n]=0;
                c.text(r.x+2,r.y+2,16,name,r.x+r.w-2);if(country)c.box(x-1,y-1,3,3);++out.names;break;
            }
        });
    }
    if(detached)ink.locator();
    scaleNorth(c,p);return out;
}
}
