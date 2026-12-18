// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "map_camera.h"
#include "terrain_draw.h"
#include "card_scenery.h"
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
    // Identical Bresenham path for solid, interior rails and ribbon spans.
    // The thin pen and the two crosses need one address calculation per step.
    template<bool Black> __attribute__((optimize("O3")))
    void solid(int x,int y,int x1,int y1,int width){
        int ax=std::abs(x1-x),sx=x<x1?1:-1,ay=-std::abs(y1-y),sy=y<y1?1:-1,err=ax+ay;
        auto mark=[](uint8_t* d,unsigned mask){if(Black)*d|=mask;else *d&=~mask;};
        constexpr int stride=field::Stride;
        for(;;){
            uint8_t* d=c.fb+(539-x)*stride+y/8;
            unsigned bit=128u>>(y%8),centre=bit;
            if(width>=2){
                mark(d-stride,bit);
                if(bit==1)mark(d+1,128);else centre|=bit>>1;
                if(width==3){
                    mark(d+stride,bit);
                    if(bit==128)mark(d-1,1);else centre|=bit<<1;
                }
            }
            mark(d,centre);
            if(x==x1 && y==y1)break;
            int e=2*err;if(e>=ay){err+=ay;x+=sx;}if(e<=ax){err+=ax;y+=sy;}
        }
    }
    // The clipped endpoints below use a + t*(b-a). Preserve this rounding
    // order at t=1 so a preview and a complete map cover the same pixels.
    __attribute__((always_inline)) bool interior(field::V a,field::V b,int width,bool black){
        int x=int(a.x+.5f),y=int(a.y+.5f);
        int u=int(a.x+(b.x-a.x)+.5f),v=int(a.y+(b.y-a.y)+.5f);
        if(unsigned(x-1)>=538 || unsigned(u-1)>=538 || unsigned(y-1)>=MapRows-2 || unsigned(v-1)>=MapRows-2)return false;
        if(black)solid<true>(x,y,u,v,width);else solid<false>(x,y,u,v,width);
        return true;
    }
    void segment(field::V a,field::V b,int width=1,int dash=0,bool black=true){
        if(!dash && width<=3 && interior(a,b,width,black))return;
        clipped(a,b,width,dash,black);
    }
    void clipped(field::V a,field::V b,int width,int dash,bool black){
        float dx=b.x-a.x,dy=b.y-a.y,lo=0,hi=1;
        auto bound=[&](float v,float room){
            if(v==0)return room>=0;
            float t=room/v;if(v<0)lo=std::max(lo,t);else hi=std::min(hi,t);return lo<=hi;
        };
        // Most edges lie entirely on the sheet. Reserve division for clipped edges.
        auto inside=[](field::V u){return u.x>=-2 && u.x<=541 && u.y>=-2 && u.y<=MapRows+1;};
        if(!(inside(a) && inside(b)) &&
           (!bound(-dx,a.x+2) || !bound(dx,541-a.x) || !bound(-dy,a.y+2) || !bound(dy,MapRows+1-a.y)))return;
        auto round=[](float x){return x<.5f?int(lroundf(x)):int(x+.5f);};
        int x=round(a.x+lo*dx),y=round(a.y+lo*dy),x1=round(a.x+hi*dx),y1=round(a.y+hi*dy);
        int ax=std::abs(x1-x),sx=x<x1?1:-1,ay=-std::abs(y1-y),sy=y<y1?1:-1,err=ax+ay;
        for(int step=0;;++step){
            if(!dash || (dash==2?step%4<3:step%12<8)){
                dot(x,y,black);if(width>1){dot(x+1,y,black);dot(x,y+1,black);}if(width>2){dot(x-1,y,black);dot(x,y-1,black);}
                if(width>3){for(int j=-width/2;j<=width/2;++j){int k=width/2-std::abs(j)/2;for(int i=-k;i<=k;++i)dot(x+i,y+j,black);}}
            }
            if(x==x1 && y==y1)break;
            int e=2*err;if(e>=ay){err+=ay;x+=sx;}if(e<=ax){err+=ax;y+=sy;}
        }
    }
    void halo(int x,int y,int h,const char* s){
        int w=h/2;for(;*s;++s,x+=w){auto bits=c.glyph(uint8_t(*s),h);if(!bits)continue;
            uint32_t rows[36]{};for(int j=0;j<h;++j){uint32_t r=0;for(int i=0;i<w;++i){
                int b=j*w+i;if(bits[b/8]&(128>>(b%8)))r|=1u<<i;}
                r|=r<<1;r|=r<<2;r|=r<<1;for(int k=0;k<5;++k)rows[j+k]|=r;
            }
            for(int j=0;j<h+4;++j)for(auto r=rows[j];r;r&=r-1)dot(x-2+__builtin_ctz(r),y-2+j,false);
        }
    }
    void station(int x,int y){for(int j=-4;j<=4;++j)for(int i=-4;i<=4;++i){int d=i*i+j*j;if(d<=18)dot(x+i,y+j,d>=7);}}
    void summit(int x,int y){
        // Same upright hollow peak as the printed pilot, with a white margin over the hatching.
        for(int dy=-6;dy<=5;++dy){int w=(dy+6)/2+1;for(int dx=-w;dx<=w;++dx)dot(x+dx,y+dy,false);}
        for(int dy=-5;dy<=4;++dy){int w=(dy+6)/2;for(int dx=-w;dx<=w;++dx)
            if(dy>=3 || std::abs(dx)>=w-1)dot(x+dx,y+dy);}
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
    int bar=1;for(int n:{2,5,10,20,50,100,200,500,1000,2000,5000,10000,20000,50000,100000,200000,500000})if(n<=p.scale*77)bar=n;
    int width=std::max(1,int(lroundf(bar/p.scale)));char label[16];
    if(bar>=1000)std::snprintf(label,sizeof(label),"%d km",bar/1000);else std::snprintf(label,sizeof(label),"%d m",bar);
    c.box(0,MapRows,540,1);c.box(8,StatusY+7,width,2);c.box(8,StatusY+3,2,9);c.box(7+width,StatusY+3,2,9);
    c.text(15+width,StatusY,16,label,StatusX-2);c.text(516,StatusY,16,"N",536);
    int x=497,y=StatusY+8;float u=-p.ux,v=-p.uy;
    for(int i=-9;i<=9;++i){int a=x+int(lroundf(u*i)),b=y+int(lroundf(v*i));c.box(a,b,2,2);
        if(i>=2){int half=(10-i)/2;for(int j=-half;j<=half;++j)c.box(a+int(lroundf(-v*j)),b+int(lroundf(u*j)),1,1);}}
}
struct SheetStats {unsigned lines=0,names=0,summits=0,water=0,contours=0,tiles=0,calls=0;};
constexpr unsigned ServiceStop=4;
struct MapStop {field::V xy{};const char* name=nullptr;};
inline bool overlaps(HitRect a,HitRect b){return a.x<b.x+b.w && b.x<a.x+a.w && a.y<b.y+b.h && b.y<a.y+a.h;}
inline HitRect markerBox(const Page& page,field::V at,int radius=17){
    auto p=page.pixel(at);
    return {int(lroundf(p.x))-radius,int(lroundf(p.y))-radius,2*radius+1,2*radius+1};
}
// Preserve the compositor's accepted label bounds when the live rail layer moves.
struct LabelFrames {
    struct Frame {uint16_t x,y,w,h;};
    Frame rects[64];unsigned n=0;
    void add(HitRect r){
        if(n<64)rects[n++]={uint16_t(r.x),uint16_t(r.y),uint16_t(r.w),uint16_t(r.h)};
    }
    bool touches(HitRect box)const{
        for(unsigned i=0;i<n;++i){auto r=rects[i];if(overlaps(box,{r.x,r.y,r.w,r.h}))return true;}
        return false;
    }
};
struct ServiceLabels {
    const ridebook::Timetable* tt=nullptr;ridebook::RunPlan plan{};int focus=0;MapStop stops[4]{};LabelFrames* protect=nullptr;
    HitRect marker{};int header=0,bottom=MapRows-TripRows;
    template<class F> void visit(F label)const{
        for(const auto& s:stops)if(s.name && *s.name)
            label(s.xy,ServiceStop,255u,(const uint8_t*)s.name,std::min<size_t>(39,strlen(s.name)));
        if(!tt || !plan.n)return;
        auto put=[&](int i){if(unsigned(i)>=plan.n || (plan.flags(i)&2))return;
            auto& a=plan.stop(i);auto name=tt->name(a.id);if(!name || !*name)return;
            label(field::V{a.east,a.north},ServiceStop,255u,(const uint8_t*)name,std::min<size_t>(39,strlen(name)));};
        int first=std::clamp(focus,0,int(plan.n)-1);put(first);
        for(int d=1;d<int(plan.n);++d){put(first+d);put(first-d);}
    }
};
inline int nextMapCall(const ridebook::RunPlan& q,float chain,int prediction){
    if(!q.n)return 0;
    if(unsigned(prediction)<q.n)return prediction;
    int d=q.stop(q.n-1).chain>=q.stop(0).chain?1:-1;
    for(unsigned i=0;i<q.n;++i)if(!(q.flags(i)&2) && (chain<0 || d*(q.stop(i).chain-chain)>=-65))return int(i);
    return int(q.n-1);
}
// Place the service calls first. The ordinary map supplies settlements, stations and summits.
// Keep accepted text and symbols separate so another label can use a gap between them.
template<class List,class Placed> void sheetLabels(List list,CardInk& c,const Page& p,bool detached,SheetStats& out,Placed placed,bool sparseTowns=false,HitRect marker={},int header=0,int bottom=MapRows-TripRows){
    SheetInk ink{c};HitRect occupied[3+2*64];Point peaks[64];const uint8_t* shown[64]{};uint8_t lengths[64]{};unsigned used=0;
    occupied[used++]={4,4,125,28};occupied[used++]=Spinner;if(detached)occupied[used++]=Locate;
    const int safe=bottom-3;bool country=p.scale>=160;
    auto clear=[&](HitRect r){
        if(r.x<3 || r.y<header+3 || r.x+r.w>537 || r.y+r.h>safe)return false;
        for(unsigned i=0;i<used;++i)if(overlaps(r,occupied[i]))return false;
        return true;
    };
    list([&](field::V a,unsigned kind,unsigned rank,const uint8_t* s,unsigned n){
        unsigned cityRank=p.scale>4500?238:p.scale>1800?222:201;
        if(out.names==64 || (kind<2 && ((country && (kind!=1 || rank<cityRank)) ||
            (p.scale>22 && kind==1 && rank<163 && (!sparseTowns || out.names>=10)) || (!country && p.scale>=12 && out.names>=23))))return;
        auto uv=p.pixel(a);if(uv.x<4 || uv.x>535 || uv.y<4 || uv.y>safe-4)return;
        for(unsigned i=0;i<out.names;++i)if(lengths[i]==n && !memcmp(shown[i],s,n))return;
        bool call=kind==ServiceStop;
        int preferred=(kind==0 || call) && !country && (!call || n<=27)?24:16;
        int x=int(lroundf(uv.x)),y=int(lroundf(uv.y));
        if(kind==2 && p.scale>=12){for(unsigned i=0;i<out.summits;++i){int dx=x-peaks[i].x,dy=y-peaks[i].y;
            if(dx*dx+dy*dy<90*90)return;}} // One legible summit slot per neighbourhood at this zoom.
        HitRect mark=kind==2?HitRect{x-6,y-6,13,12}:call || (!kind && p.scale<65)?HitRect{x-4,y-4,9,9}:
                     country?HitRect{x-1,y-1,3,3}:HitRect{};
        if(mark.w && !clear(mark))return;
        // Leave the 16-pixel train marker clear when it sits at its stop.
        for(int h=preferred;h>=(call?16:preferred);h-=8){int w=h/2*int(n)+4,pad=call?18:8;
            const HitRect spots[]={{kind==3?x-w/2:x+pad,y-h/2-2,w,h+4},{x-pad-w,y-h/2-2,w,h+4},{x-w/2,y-(call?pad+4:10)-h,w,h+4},{x-w/2,y+pad,w,h+4},
                                   {x+pad+1,y-pad-4-h,w,h+4},{x+pad+1,y+pad+2,w,h+4},{x-w-pad-1,y-pad-4-h,w,h+4},{x-w-pad-1,y+pad+2,w,h+4}};
            // The marker can sit on another track, away from the stop symbol.
            for(auto r:spots)if((!marker.w || !overlaps(marker,r)) && clear(r)){
                shown[out.names]=s;lengths[out.names]=n;
                occupied[used++]=p.scale>=12?HitRect{r.x-4,r.y-7,r.w+8,r.h+14}:r;
                if(mark.w){occupied[used++]=mark;if(kind==2){ink.summit(x,y);peaks[out.summits++]={x,y};}
                    else if(country && !call)c.box(mark.x,mark.y,mark.w,mark.h);
                    else ink.station(x,y);}
                char name[40];memcpy(name,s,n);name[n]=0;
                if(call || (kind==2 && p.scale>=12))ink.white(r.x,r.y,r.w,r.h);else ink.halo(r.x+2,r.y+2,h,name);
                c.text(r.x+2,r.y+2,h,name,r.x+r.w-2);
                ++out.names;out.calls+=call;placed(kind,r,mark,name);return;
            }
        }
    });
}
}
