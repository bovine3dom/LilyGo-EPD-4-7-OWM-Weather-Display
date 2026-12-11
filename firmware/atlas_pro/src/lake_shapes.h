// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "elevation.h"
#include "map_camera.h"
namespace badge {
struct LakeShapes {
    const uint8_t* data=nullptr;unsigned count=0,seaStrips=0;MapBuf<uint8_t> mask;static constexpr int Stride=68;
    bool open(const uint8_t* b,size_t len){
        data=nullptr;count=seaStrips=0;if(!b || len<12 || memcmp(b,"LAK1",4) || val<uint32_t>(b+8)!=len)return false;
        unsigned strips=0,n=val<uint32_t>(b+4);if(!n || n>6000)return false;const uint8_t* p=b+12,*end=b+len;
        for(unsigned j=0;j<n;++j){if(end-p<24)return false;int x=val<int32_t>(p),y=val<int32_t>(p+4),xx=val<int32_t>(p+8),yy=val<int32_t>(p+12);unsigned pts=val<uint32_t>(p+16),a=val<uint16_t>(p+22),names=p[20];
            if(x< -1000000 || y< -1000000 || xx>1000000 || yy>1000000 || xx<x || yy<y || pts<4 || pts>65535 || a>5 || names>38 || (p[21]>3 && (p[21]!=6 || pts<5)) || size_t(end-p)<24+names+4*(pts+a))return false;
            bool sea=p[21]&4;p+=24+names;
            if(sea){auto q=p+4*a,corner=q+4*(pts-3);
                if(val<uint16_t>(corner)!=val<uint16_t>(corner-4) || val<uint16_t>(corner+4)!=val<uint16_t>(q) ||
                   val<uint16_t>(corner+2) || val<uint16_t>(corner+6))return false;
                ++strips;}
            for(unsigned i=0;i<pts+a;++i,p+=4)if(x+4*val<uint16_t>(p)>xx || y+4*val<uint16_t>(p+2)>yy)return false;
            if(memcmp(p-4*pts,p-4,4))return false;}
        if(p!=end)return false;
        mask.reset((uint8_t*)ps_malloc(MapRows*Stride));if(!mask)return false;data=b+12;count=n;seaStrips=strips;return true;
    }
    template<class F> void visit(const Page& pg,F f,bool shoreOnly=false)const{
        float rx=pg.scale*(270*fabsf(pg.uy)+MapRows*.5f*fabsf(pg.ux)),ry=pg.scale*(270*fabsf(pg.ux)+MapRows*.5f*fabsf(pg.uy));
        auto p=data;for(unsigned i=0;i<count;++i){int x=val<int32_t>(p),y=val<int32_t>(p+4);unsigned n=val<uint32_t>(p+16),a=val<uint16_t>(p+22);auto name=p+24,q=name+p[20],end=q+4*(a+n);
            if(x<=pg.x+rx && val<int32_t>(p+8)>=pg.x-rx && y<=pg.y+ry && val<int32_t>(p+12)>=pg.y-ry && (pg.scale<160 || (p[21]&2))){
                auto point=[&](unsigned j){return field::V{float(x+4*val<uint16_t>(q+4*j)),float(y+4*val<uint16_t>(q+4*j+2))};};
                // The last three sea-strip edges close the fill at the chart boundary.
                f(point,a,n-(shoreOnly && (p[21]&4)?3:0),name,p[20]);}p=end;}
    }
    // Half-open scan-line crossings. Clamp left crossings to the first pixel: a viewport
    // completely inside a lake still fills correctly. Inner rings restore the islands.
    template<class Paint> unsigned fill(const Page& p,Paint paint){
        if(!mask)return 0;
        memset(mask.get(),0,MapRows*Stride);unsigned rings=0;
        visit(p,[&](auto point,unsigned a,unsigned n,const uint8_t*,unsigned){++rings;auto u=p.pixel(point(a));
            for(unsigned k=1;k<n;++k){auto v=p.pixel(point(a+k));float dy=v.y-u.y;
                if(fabsf(dy)>.0001f){int lo=std::max(0,int(ceilf(std::min(u.y,v.y)-.5f))),hi=std::min(MapRows,int(ceilf(std::max(u.y,v.y)-.5f)));
                    float slope=(v.x-u.x)/dy,x=u.x+(lo+.5f-u.y)*slope;for(int y=lo;y<hi;++y,x+=slope){int ix=std::max(0,int(ceilf(x-.5f)));if(ix<540)mask.get()[y*Stride+ix/8]^=1<<(ix%8);}}
                u=v;}});
        if(!rings)return 0;
        for(int y=0;y<MapRows;++y){uint8_t carry=0;for(int i=0;i<Stride;++i){auto& b=mask.get()[y*Stride+i];uint8_t s=b;
            s^=s<<1;s^=s<<2;s^=s<<4;b=s^carry;carry=b&128?255:0;
            if(b)for(unsigned j=0;j<8 && 8*i+int(j)<540;++j)if(b&(1<<j))paint(8*i+j,y);}}
        return rings;
    }
    template<class F> void labels(const Page& p,F place)const{
        if(!mask || p.scale>=160)return;
        visit(p,[&](auto point,unsigned a,unsigned n,const uint8_t* name,unsigned len){if(!len)return;
            float best=1e20f;field::V anchor{};for(unsigned j=0;j<a;++j){auto w=point(j),z=p.pixel(w);int x=int(lroundf(z.x)),y=int(lroundf(z.y));
                if(x<5 || x>=535 || y<5 || y>=MapRows-TripRows-5 || !(mask.get()[y*Stride+x/8]&(1<<(x%8))))continue;
                float d=(x-270)*(x-270)+(y-460)*(y-460);if(d<best){best=d;anchor=w;}}
            if(best==1e20f){ // The centre or all name anchors of a long lake can be several screens away.
                const Point samples[]={{270,460},{270,184},{270,736},{135,230},{405,230},{135,690},{405,690}};
                for(auto v:samples){if(!(mask.get()[v.y*Stride+v.x/8]&(1<<(v.x%8))))continue;
                    auto w=worldAt(p,v.x,v.y),prev=point(a);bool inside=false;
                    for(unsigned i=1;i<n;++i){auto q=point(a+i);if((q.y>w.y)!=(prev.y>w.y) && w.x<(prev.x-q.x)*(w.y-q.y)/(prev.y-q.y)+q.x)inside=!inside;prev=q;}
                    if(inside){anchor=w;best=0;break;}}
            }
            if(best<1e20f)place(anchor,3u,200u,name,len);});
    }
};
}
