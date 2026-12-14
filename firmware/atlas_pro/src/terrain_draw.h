// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "close_relief.h"
#include "regional_relief.h"
#include "map_camera.h"
namespace badge {
inline int fmodi(int n,int m){int v=n%m;return v<0?v+m:v;}
struct LiveShade {
    const uint8_t* operator()(int,int)const{return nullptr;}
};
// Clip a cell to its 200 m contour levels. Vertices are shared with the next tile.
template<class Ink,class Paint=LiveShade>
unsigned drawGround(Terrain& dem,Ink& ink,const Page& p,float rx,float ry,unsigned& tiles,CloseRelief* close=nullptr,Paint paint={}){
    const int side=ElevGrid::Side,pitch=p.scale>=12?16:12;
    int X=int(floorf((p.x*p.uy-p.y*p.ux)/p.scale))-270,Y=int(floorf(-(p.x*p.ux+p.y*p.uy)/p.scale))-MapRows/2;
    float west=p.x-rx,east=p.x+rx,south=p.y-ry,north=p.y+ry,dx=p.scale*p.uy,dy=-p.scale*p.ux;
    close=p.scale<10?close:nullptr;if(close)close->window(west,south,east,north);
    auto regional=dem.regional;bool closeRegion=regional && p.scale<10 && (!close || !close->complete()) && dem.grid.alloc();if(closeRegion)regional->window(west,south,east,north);
    unsigned segments=0;
    for(int ty=int(floorf(south/side));ty<=int(floorf(north/side));++ty)for(int tx=int(floorf(west/side));tx<=int(floorf(east/side));++tx){
        float x0=tx*side,y0=ty*side;auto centre=p.pixel({x0+side*.5f,y0+side*.5f});float half=side*.5f*(fabsf(p.ux)+fabsf(p.uy))/p.scale;
        int left=std::max(0,int(floorf(centre.x-half))-1),right=std::min(540,int(ceilf(centre.x+half))+1);
        int top=std::max(0,int(floorf(centre.y-half))-1),bottom=std::min(MapRows,int(ceilf(centre.y+half))+1);
        if(left>=right || top>=bottom)continue;
        auto painted=paint(tx,ty);
        if(!painted && !dem.load(tx,ty))continue;
        auto& g=dem.grid;++tiles;
        int cell=painted?96:g.cell,n=painted?128:g.n;
        float inv=1.f/cell;
        for(int y=top;y<bottom;++y){auto w=worldAt(p,left,y);float a=(w.x-x0)*inv,b=(w.y-y0)*inv;
            auto strokes=[&](int origin,int mod,int threshold) __attribute__((optimize("O3"))){int first=fmodi(origin-left,mod);float i=a+first*dx*inv,j=b+first*dy*inv,di=mod*dx*inv,dj=mod*dy*inv;
                for(int x=left+first;x<right;x+=mod,i+=di,j+=dj)if(i>=0 && j>=0 && i<n && j<n){
                    int v=close?close->tone(x0+i*cell,y0+j*cell):-1;
                    if(v<0 && closeRegion)v=regional->tone(x0+i*cell,y0+j*cell);
                    if(v<0 && painted)v=(painted[32*int(j)+int(i)/4]>>(6-2*(int(i)%4)))&3;
                    if((v<0?g.tone(int(i),int(j)):v)>=threshold)ink.dot(x,y);
                }};
            strokes(-X-Y-y,pitch,1);strokes(-X-Y-y+pitch/2,pitch,2);strokes(y-X+Y,p.scale>=12?12:10,3);
        }
        if(p.scale<10)continue; // At station scale the target uses hatching and shorelines.
        if(regional && (painted || regional->owns(g)) && regional->contours(tx,ty,p.scale>=36,west-x0,south-y0,east-x0,north-y0,
            [&](int a,int b,int c,int d){ink.segment(p.pixel({x0+a,y0+b}),p.pixel({x0+c,y0+d}));++segments;}))continue;
        // A missing contour object still needs the ordinary height grid.
        if(painted){if(!dem.load(tx,ty))continue;inv=1.f/g.cell;}
        int i0=std::max(0,int(floorf((west-x0)*inv))),i1=std::min(g.n,int(ceilf((east-x0)*inv)));
        int j0=std::max(0,int(floorf((south-y0)*inv))),j1=std::min(g.n,int(ceilf((north-y0)*inv)));
        for(int j=j0;j<j1;++j)for(int i=i0;i<i1;++i){int z[]={g.height(i,j),g.height(i+1,j),g.height(i+1,j+1),g.height(i,j+1)};
            auto mm=std::minmax_element(z,z+4);if(*mm.first==INT16_MIN)continue;
            float x=x0+i*g.cell,y=y0+j*g.cell;
            for(int level=*mm.first-fmodi(*mm.first,50)+50;level<=*mm.second;level+=50){
                field::V cut[4];int k=0;
                for(int h=0;h<4;++h){int q=(h+1)%4;if((z[h]<level)==(z[q]<level))continue;
                    float t=(level-z[h])*float(g.cell)/(z[q]-z[h]);
                    cut[k++]=p.pixel(h==0?field::V{x+t,y}:h==1?field::V{x+g.cell,y+t}:h==2?field::V{x+g.cell-t,y+g.cell}:field::V{x,y+g.cell-t});}
                if(k==4 && ((z[0]+z[1]+z[2]+z[3]<4*level)!=(z[0]<level)))std::swap(cut[1],cut[3]);
                for(int h=0;h+1<k;h+=2){ink.segment(cut[h],cut[h+1]);++segments;}
            }
        }
    }
    return segments;
}
}
