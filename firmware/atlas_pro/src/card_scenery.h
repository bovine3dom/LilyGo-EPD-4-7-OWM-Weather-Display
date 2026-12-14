// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "elevation.h"
#include "terrain_draw.h"
#include "trip_screens.h"
namespace badge {
struct WaterPattern {
    int x,y;bool stipple;
    explicit WaterPattern(const Page& p):x(int(floorf((p.x*p.uy-p.y*p.ux)/p.scale))-270),y(int(floorf(-(p.x*p.ux+p.y*p.uy)/p.scale))-MapRows/2),stipple(p.scale<160){}
    bool black(int col,int row)const{int r=y+row;return stipple && r%13==0 && fmodi(x+col+r/13*7,31)<3;}
};
// One redraw uses a bounded tile window. Keep staged crossings, shore ink and text independent of the base.
class CardScenery {
    static constexpr int Ext=16384,Stride=68,Group=256;static constexpr unsigned MaxBlock=512*1024;
    struct Name {int x,y;int16_t score;uint8_t kind,rank,len;char text[39];};
    MapBuf<Name> names;MapBuf<uint8_t> fill,stroke,block;unsigned cap=0,used[4]{},count=0,edges=0;bool ready=false;
    static int group(unsigned k){return k==2?2:k==3?1:0;}
    static bool first(const Name& a,const Name& b){int ga=group(a.kind),gb=group(b.kind);if(ga!=gb)return ga<gb;
        if(a.score!=b.score)return a.score>b.score;
        if(a.kind!=b.kind)return a.kind<b.kind;
        int cmp=strcmp(a.text,b.text);return cmp?cmp<0:a.x!=b.x?a.x<b.x:a.y<b.y;}
    void name(const Page& pg,int x,int y,const uint8_t* d){auto uv=pg.pixel({float(x),float(y)});
        if(uv.x<4 || uv.x>535 || uv.y<4 || uv.y>MapRows-TripRows-7)return;
        Name v{x,y,val<int16_t>(d+6),d[4],d[5],d[8],{}};memcpy(v.text,d+9,v.len);
        // The station dot already identifies the feature. Retain the full source name in the card object.
        constexpr char suffix[]=" Railway Station";unsigned cut=sizeof(suffix)-1;
        if(!v.kind && v.len>cut && !memcmp(v.text+v.len-cut,suffix,cut)){v.len-=cut;v.text[v.len]=0;}
        auto a=names.get()+Group*v.kind;auto& n=used[v.kind];if(n==Group){if(!first(v,a[0]))return;std::pop_heap(a,a+n,first);--n;}
        a[n++]=v;std::push_heap(a,a+n,first);
    }
    void cross(field::V a,field::V b){float dy=b.y-a.y;if(fabsf(dy)<.0001f)return;
        int lo=std::max(0,int(ceilf(std::min(a.y,b.y)-.5f))),hi=std::min(MapRows,int(ceilf(std::max(a.y,b.y)-.5f)));
        float m=(b.x-a.x)/dy;for(int y=lo;y<hi;++y){int x=std::max(0,int(ceilf(a.x+(y+.5f-a.y)*m-.5f)));if(x<540)fill.get()[y*Stride+x/8]^=1<<(x%8);}}
public:
    unsigned tiles=0,bytes=0;
    template<class Ink> bool prepare(MapBytes file,const Page& p,bool continental=false){
        ready=false;count=edges=bytes=tiles=0;std::fill_n(used,4,0u);
        alignas(4) uint8_t idx[512];if(file.len>(1u<<30) || !file.get(0,idx,512) || memcmp(idx,"ESC1",4) || val<uint16_t>(idx+4)!=1 || val<uint16_t>(idx+6)!=3 ||
            val<uint32_t>(idx+8)!=file.len || val<uint32_t>(idx+16)!=0x43484731 || mapCrc(idx,508)!=val<uint32_t>(idx+508))return false;
        unsigned tag=val<uint32_t>(idx+508),start=val<uint32_t>(idx+12),next=1,level=p.scale<48?0:p.scale<200?1:2;
        if(!std::isfinite(p.scale) || !std::isfinite(p.ux) || !std::isfinite(p.uy) || p.scale<=0 || p.scale>(continental?ChartBounds::ScaleLimit:850) || fabsf(p.ux*p.ux+p.uy*p.uy-1)>.001f)return false;
        for(int i=0;i<3;i++){auto r=idx+20+12*i;int x=val<int16_t>(r),y=val<int16_t>(r+2),nx=val<uint16_t>(r+4),ny=val<uint16_t>(r+6);
            if(!nx || !ny || nx>512 || ny>512 || abs(x)>512 || abs(y)>512 || val<uint32_t>(r+8)!=next)return false;
            next+=(nx*ny+40)/41;}
        if(start!=next*512 || start>file.len)return false;
        auto r=idx+20+12*level;int x0=val<int16_t>(r),y0=val<int16_t>(r+2),nx=val<uint16_t>(r+4),ny=val<uint16_t>(r+6),step=Ext<<(2*level),q=step/Ext;
        unsigned off=val<uint32_t>(r+8),page=0;float rx=p.scale*(270*fabsf(p.uy)+MapRows*.5f*fabsf(p.ux)),ry=p.scale*(270*fabsf(p.ux)+MapRows*.5f*fabsf(p.uy));
        int w=std::max(x0,int(floorf((p.x-rx)/step))),e=std::min(x0+nx-1,int(floorf((p.x+rx)/step)));
        int s=std::max(y0,int(floorf((p.y-ry)/step))),n=std::min(y0+ny-1,int(floorf((p.y+ry)/step)));
        if(e<w || n<s || (e-w+1)*(n-s+1)>(continental?512:128))return false;
        if(!names)names.reset((Name*)ps_malloc(Group*4*sizeof(Name)));
        if(!fill)fill.reset((uint8_t*)ps_malloc(MapRows*Stride));
        if(!stroke)stroke.reset((uint8_t*)ps_malloc(field::Plane));
        if(!names || !fill || !stroke)return false;
        memset(fill.get(),0,MapRows*Stride);CardInk st{stroke.get(),{}};st.clear();Ink ink{st};
        for(int y=s;y<=n;y++)for(int x=w;x<=e;x++){int id=(y-y0)*nx+x-x0;unsigned pg=off+id/41;
            if(page!=pg){if(!file.get(pg*512,idx,512) || memcmp(idx,"ESI2",4) || val<uint32_t>(idx+4)!=pg || val<uint32_t>(idx+8)!=tag || mapCrc(idx,508)!=val<uint32_t>(idx+508))return false;
                page=pg;bytes+=512;}
            auto d=idx+12+12*(id%41);unsigned at=val<uint32_t>(d),len=val<uint32_t>(d+4),crc=val<uint32_t>(d+8);++tiles;
            auto pixel=[&](int a,int b){return p.pixel({float(x*step+q*a),float(y*step+q*b)});};
            auto solid=[&](){auto a=pixel(0,0),b=pixel(Ext,0),c=pixel(Ext,Ext),d=pixel(0,Ext);cross(a,b);cross(b,c);cross(c,d);cross(d,a);};
            if(!len){if(at || crc>1)return false;if(crc)solid();continue;}
            if(len<5 || len>MaxBlock || at<start || at>file.len || len>file.len-at)return false;
            if(cap<len){block.reset();block.reset((uint8_t*)ps_malloc(len));cap=block?len:0;if(!cap)return false;}
            for(unsigned k=0;k<len;){unsigned z=std::min(60000u,len-k);if(!file.get(at+k,block.get()+k,z))return false;k+=z;}
            bytes+=len;const uint8_t* b=block.get(),*end=b+len;if(mapCrc(b,len)!=crc || b[4]>1)return false;
            unsigned paths=val<uint16_t>(b),nn=val<uint16_t>(b+2);if(b[4])solid();b+=5;
            for(unsigned j=0;j<paths;j++){
                if(end-b<3)return false;
                bool line=b[0];unsigned np=val<uint16_t>(b+1);if(b[0]>1 || np<(line?2u:4u) || size_t(end-b-3)<4u*np)return false;b+=3;
                if(!line && memcmp(b,b+4*(np-1),4))return false;
                int px=0,py=0;field::V prev{};for(unsigned i=0;i<np;i++,b+=4){int a=val<uint16_t>(b),v=val<uint16_t>(b+2);if(a>Ext || v>Ext)return false;
                    auto uv=pixel(a,v);if(i){if(!line)cross(prev,uv);
                        // The cut that closes a tile has no ink. Neighbouring fill rings cancel along that side.
                        if(line || !((a==px && (a==0 || a==Ext)) || (v==py && (v==0 || v==Ext)))){ink.segment(prev,uv,1,line && p.scale>=12);++edges;}}
                    prev=uv;px=a;py=v;}}
            for(unsigned i=0;i<nn;i++){if(end-b<9 || b[4]>3 || !b[8] || b[8]>38 || end-b<9+b[8])return false;
                int a=val<uint16_t>(b),v=val<uint16_t>(b+2);if(a>=Ext || v>=Ext)return false;name(p,x*step+q*a,y*step+q*v,b);b+=9+b[8];}
            if(b!=end)return false;
        }
        for(int y=0;y<MapRows;y++){uint8_t carry=0;for(int j=0;j<Stride;j++){auto& b=fill.get()[y*Stride+j];uint8_t v=b;v^=v<<1;v^=v<<2;v^=v<<4;b=v^carry;carry=b&128?255:0;}}
        for(int k=0;k<4;k++){auto src=names.get()+Group*k;if(used[k])memmove(names.get()+count,src,used[k]*sizeof(Name));count+=used[k];}
        std::sort(names.get(),names.get()+count,first);ready=true;return true;
    }
    template<class Ink> unsigned paint(Ink& ink,const Page& p,bool blank=false)const{
        if(!ready)return 0;
        // A wide, blank sheet needs only the precomposed shore, river and lake strokes.
        if(blank && p.scale>=160){memcpy(ink.c.fb,stroke.get(),field::Plane);return edges;}
        WaterPattern water(p);
        for(int y=0;y<MapRows;y++)for(int j=0;j<Stride;j++)for(unsigned v=fill.get()[y*Stride+j];v;v&=v-1){int x=j*8+__builtin_ctz(v);if(x<540)ink.dot(x,y,water.black(x,y));}
        for(unsigned i=0;i<field::Plane;i++)ink.c.fb[i]|=stroke.get()[i];
        return edges;
    }
    template<class F> void labels(const Page& p,F place)const{if(!ready)return;
        for(unsigned i=0;i<count;i++){const auto& a=names.get()[i];field::V v{float(a.x),float(a.y)};
            if(a.kind==3){if(p.scale>=160)continue;auto uv=p.pixel(v);int x=int(lroundf(uv.x)),y=int(lroundf(uv.y));if(!(fill.get()[y*Stride+x/8]&(1<<(x%8))))continue;}
            place(v,a.kind,a.rank,(const uint8_t*)a.text,a.len);}}
};
}
