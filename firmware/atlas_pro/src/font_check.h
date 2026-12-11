// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Adafruit_GFX.h>
#include "book.h"
namespace badge {
struct ProbeCanvas: GFXcanvas1 {
    explicit ProbeCanvas(uint8_t* dst):GFXcanvas1(960,540,false){buffer=dst;}
    ~ProbeCanvas(){buffer=nullptr;}
};
inline void drawProbe(Book& book,uint8_t* frame,int rotation){
    memset(frame,0,field::Plane);ProbeCanvas c(frame);c.setRotation(rotation);c.setTextColor(1);c.setTextWrap(false);
    struct Row{uint8_t n,k;int y;const char* text;};
    Row rows[]={{24,1,24,"24 px   Murg / Chur"},{32,1,94,"32 px   Murg / Chur"},{24,2,187,"24 px x2"},{32,2,309,"32 px x2"},{24,1,445,"S3: menu"}};
    GFXglyph glyph[95];GFXfont f{};
    for(auto r:rows){
        int w=r.n/2;auto data=book.diagnostic(r.n==24?"F024":"F032");if(data.len!=unsigned(95*w*r.n/8))return;
        for(int i=0;i<95;++i)glyph[i]={uint16_t(i*w*r.n/8),uint8_t(w),r.n,uint8_t(w),0,0};
        f={(uint8_t*)data.p,glyph,32,126,r.n};c.setFont(&f);c.setTextSize(r.k);c.setCursor(17,r.y);c.print(r.text);
    }
}
inline void checkFonts(Book& book,uint8_t* ref,uint8_t* frame){
    auto part=book.diagnostic("FREF");
    if(tinfl_decompress_mem_to_mem(ref,field::Plane,part.p,part.len,TINFL_FLAG_PARSE_ZLIB_HEADER)!=field::Plane){Serial.println("FONT reference decode failed");return;}
    auto readPixel=[](const uint8_t* p,int x,int y){return (p[y*field::Stride+x/8]>>(7-x%8))&1;};
    for(int rot:{0,3}){
        drawProbe(book,frame,rot);unsigned diff=0;
        for(int y=0;y<960;++y)for(int x=0;x<540;++x){
            int rx=rot?y:x,ry=rot?539-x:y;int actual=rx<960 && ry<540?readPixel(frame,rx,ry):0;
            diff+=actual!=readPixel(ref,y,539-x);}
        Serial.printf("FONT GFX Spleen24/32 x1/x2 rot=%d differing_pixels=%u\n",rot,diff);
    }
}
}
