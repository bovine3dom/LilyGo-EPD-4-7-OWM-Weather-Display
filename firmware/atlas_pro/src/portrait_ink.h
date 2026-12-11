// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/field_atlas/ink.hpp"
#include "../../common/battery_eta.h"

namespace badge {
// Logical portrait 540 x 960. Rotation 3 maps (x,y) to (y,539-x) in the native plane.
constexpr int BottomInset=8,MapRows=960-32-BottomInset,StatusY=MapRows+8;
static_assert(StatusY%8==0 && StatusY+16<=960-BottomInset);
inline void portraitFlag(uint8_t* fb,const uint8_t* font,const char* text){
    // A temporary in-map tag for simulation, acquisition or a wake instruction. Set bits are black.
    if(!*text)return;
    int chars=std::min<int>(14,std::strlen(text));
    for(int y=6;y<30;++y)for(int x=6;x<12+8*chars;++x){
        int col=x-9,row=y-10;bool ink=y==6 || y==29 || x==6 || x==11+8*chars;
        if(col>=0 && col<8*chars && row>=0 && row<16){int c=text[col/8];
            if(c>=32 && c<127)ink=(font[(c-32)*16+row]&(128>>(col%8)))!=0;}
        auto& byte=fb[(539-x)*field::Stride+y/8];auto mask=uint8_t(128>>(y%8));
        if(ink)byte|=mask;else byte&=~mask;
    }
}
constexpr int TripRows=24;
inline void reserveTripStrip(uint8_t* fb){
    // Shift the baked scale, rule and north pointer together, once per base composition.
    for(int x=0;x<540;++x){auto row=fb+x*field::Stride;
        std::memmove(row+(MapRows-TripRows)/8,row+MapRows/8,4);
        std::memset(row+(MapRows+32-TripRows)/8,0,TripRows/8);}
}
inline void clearTripStrip(uint8_t* fb){
    for(int x=0;x<540;++x)std::memset(fb+x*field::Stride+(MapRows+32-TripRows)/8,0,TripRows/8);
}
constexpr int StatusX=144,StatusCells=29,HeightX=378,HeightCells=7,ClockX=440,ClockCells=5;
static_assert(140<StatusX && StatusX+StatusCells*8<HeightX && HeightX+HeightCells*8<ClockX && ClockX+ClockCells*8<487);
inline void portraitCells(uint8_t* fb,const uint8_t* font,int x,int cells,const char* text,bool trip){
    // One bolt in the same 8 x 16 cell as Spleen. Its ink shares rows 2..11 with the digits.
    static constexpr uint8_t bolt[16]={0,0,0x06,0x0c,0x18,0x30,0x7e,0x0c,0x18,0x30,0x20,0x40,0,0,0,0};
    size_t len=std::min<size_t>(cells,std::strlen(text));
    for(int i=0;i<cells;++i)for(int col=0;col<8;++col){
        int c=size_t(i)<len?text[i]:' ';uint16_t pixels=0;
        const uint8_t* glyph=c==h752::ChargeGlyph?bolt:c>=32 && c<127?font+(c-32)*16:nullptr;
        if(glyph)for(int j=0;j<16;++j)if(glyph[j]&(128>>col))pixels|=0x8000>>j;
        auto row=fb+(539-x-8*i-col)*field::Stride+(StatusY-(trip?TripRows:0))/8;row[0]=pixels>>8;row[1]=pixels;}
}
inline void portraitStatus(uint8_t* fb,const uint8_t* font,const char* text,bool trip=false){
    portraitCells(fb,font,StatusX,StatusCells,text,trip);
}
inline void portraitClock(uint8_t* fb,const uint8_t* font,const char* text,bool trip=false){
    portraitCells(fb,font,ClockX,ClockCells,text,trip);
}
template<class Ink> void paintTripLine(Ink& c,const char* text){
    constexpr int y=MapRows+32-TripRows+4;c.text(10,y,16,text,514);
    for(int i=0;i<5;++i){c.box(520+i,y+3+i,2,2);c.box(520+i,y+11-i,2,2);}
}
}
