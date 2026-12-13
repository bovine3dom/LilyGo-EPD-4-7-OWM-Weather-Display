// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_chart.h"
#include "elevation.h"
#include "../../../tools/field_atlas/rail_geometry.hpp"

namespace badge::card {
// Convert the SD overview samples to pen strokes. This is display geometry only.
// The matcher and the router always use the source edges and node IDs.
class RailSketch:private RailChart {
    using Box=field::tiles::Box;
    MapBuf<uint32_t> data;
    int x0=0,y0=0,width=0,height=0,cell=0;
    int stride()const{return width+2;}
    uint32_t* word(int x,int y)const{return data.get()+(y+1)*stride()+1+x/32;}
    // Three bits, west to east. The empty border also covers word boundaries.
    static unsigned window(const uint32_t* r,int i){
        if(!i)return (r[-1]>>31)|((*r&3)<<1);
        if(i==31)return (*r>>30)|((r[1]&1)<<2);
        return (*r>>(i-1))&7;
    }
    template<class Visit> void each(Visit visit)const{
        for(int y=0;y<height;++y){
            auto row=word(0,y);
            for(int col=0;col<width;++col)
                for(uint32_t bits=row[col];bits;bits&=bits-1)
                    visit(col*32+__builtin_ctz(bits),y);
        }
    }
    // Peel a filled corner only if the other samples stay connected. This
    // merges adjacent parallel tracks instead of drawing ladders between them.
    void thin(){
        each([&](int x,int y){
            auto r=word(x,y);int i=x%32;
            unsigned a=window(r-stride(),i),sides=window(r,i)&5,c=window(r+stride(),i);
            unsigned adjacent=(a&2?a:0)|(c&2?c:0);
            if(!(adjacent&sides))return;              // No filled 2 x 2 square.
            if((a&2) && (c&2) && sides==5)return;     // Interior.
            if(!(a&2) && (a&~sides))return;           // Projecting diagonal.
            if(!(c&2) && (c&~sides))return;
            *r&=~(1u<<i);
        });
    }
    // Skip diagonal shortcuts around square corners. Bits are in row order.
    unsigned links(int x,int y)const{
        auto r=word(x,y);int i=x%32;unsigned b=window(r,i)&5;
        auto across=[&](unsigned a){return (a&2)?2u:a&~b;};
        return across(window(r-stride(),i))|(b<<3)|(across(window(r+stride(),i))<<6);
    }
    static int east(int d){return d%3-1;}
    static int north(int d){return d/3-1;}
    // Smooth only bends. Keep junctions and endpoints at their sample positions.
    field::V bend(unsigned k)const{
        if(__builtin_popcount(k)!=2)return {};
        int a=__builtin_ctz(k),b=__builtin_ctz(k&(k-1));
        return {dx*cell*(east(a)+east(b))*.25f,dy*cell*(north(a)+north(b))*.25f};
    }
public:
    // The 540 x 920 camera spans at most 1,067 pixels on either grid axis.
    // Up to 350 m/px each patch covers 6.2 x 9.1 km. The next level is 4x wider.
    static constexpr int Cols=64,Rows=44;
    static int gridLevel(float scale){
        int level=0;
        for(float step=350;level+1<int(field::tiles::Levels) && scale>=step;step*=4)++level;
        return level;
    }
    bool begin(Box view,unsigned level){
        namespace t=field::tiles;
        if(!t::valid(view) || level>=t::Levels)return false;
        int scale=t::factor(level),span=scale*t::Step;
        int col=t::tx(view.w)/scale,row=t::ty(view.s)/scale;
        width=t::tx(view.e)/scale-col+1;height=(t::ty(view.n)/scale-row+1)*32;
        if(width>Cols || height>Rows*32)return false;
        x0=t::X0+col*span;y0=t::Y0+row*span;cell=span/32;
        size_t bytes=stride()*(height+2)*sizeof(uint32_t);
        data.reset((uint32_t*)ps_malloc(bytes));
        if(!data)return false;
        memset(data.get(),0,bytes);return true;
    }
    void put(Box b,const uint8_t* bits){
        int x=(b.w-x0)/cell,y=(b.s-y0)/cell;
        for(int j=0;j<32;++j)*word(x,y+j)=val<uint32_t>(bits+j*4);
    }
    template<class Line> void strokes(Line line){
        thin();
        each([&](int x,int y){
            auto centre=point(x0+x*cell+cell/2,y0+y*cell+cell/2);
            unsigned k=links(x,y);
            auto here=centre+bend(k);
            // Join the midpoints of adjacent smoothed samples. The same computation
            // on both sides of a patch boundary gives a continuous stroke.
            auto end=[&](unsigned bit){
                int d=__builtin_ctz(bit),u=x+east(d),v=y+north(d);
                auto next=point(x0+u*cell+cell/2,y0+v*cell+cell/2)+bend(links(u,v));
                return (here+next)*.5f;
            };
            if(!k)line(here,here);
            else if(__builtin_popcount(k)==2)line(end(k),end(k&(k-1)));
            else for(;k;k&=k-1)line(here,end(k));
        });
    }
};
}
