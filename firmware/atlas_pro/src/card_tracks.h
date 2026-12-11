// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "swiss_map.h"
#include "../../../tools/field_atlas/rail_tiles.hpp"
#include <new>
namespace badge {
class CardTracks {
    using Reader=field::tiles::RailTiles;using Box=field::tiles::Box;
    MapBuf<Reader> reader;MapBuf<uint8_t> mask;
    static constexpr float dx=1.11320f*.680720869f,dy=1.11132f; // chart units per E5 longitude/latitude
    static field::V point(int x,int y){return {(x-900000)*dx,(y-4710000)*dy};}
    // Fill an occupied overview cell with a rotated quadrilateral. Keep subpixel tracks visible.
    static void quad(SheetInk& ink,field::V a,field::V u,field::V v){
        auto mid=a+(u+v)*.5f;
        if(std::max(std::abs(u.x)+std::abs(v.x),std::abs(u.y)+std::abs(v.y))<1.6f){ink.dot(int(lroundf(mid.x)),int(lroundf(mid.y)));return;}
        field::V q[]={a,a+u,a+u+v,a+v};int lo=std::max(0,int(ceilf(mid.y-(fabsf(u.y)+fabsf(v.y))*.5f))),hi=std::min(MapRows,int(ceilf(mid.y+(fabsf(u.y)+fabsf(v.y))*.5f)));
        for(int y=lo;y<hi;++y){float left=1e9f,right=-1e9f;for(int j=0;j<4;++j){auto s=q[j],e=q[(j+1)%4];if((s.y>y)==(e.y>y))continue;
                float x=s.x+(e.x-s.x)*(y-s.y)/(e.y-s.y);left=std::min(left,x);right=std::max(right,x);}
            for(int x=std::max(0,int(ceilf(left))),end=std::min(540,int(ceilf(right)));x<end;++x)ink.dot(x,y);}
        ink.dot(int(lroundf(mid.x)),int(lroundf(mid.y)));
    }
public:
    int level=-1;unsigned pages=0;
    template<class Read> unsigned draw(CardInk& base,const Page& p,uint32_t bytes,Read rd){
        namespace r=field::tiles;
        if(!reader){void* mem=ps_malloc(sizeof(Reader));if(mem)reader.reset(new(mem) Reader);}
        if(!mask)mask.reset((uint8_t*)ps_malloc(field::Plane));
        pages=0;level=-1;if(!reader || !mask || !reader->open(rd,bytes))return 0;
        float rx=p.scale*(270*fabsf(p.uy)+MapRows*.5f*fabsf(p.ux)),ry=p.scale*(270*fabsf(p.ux)+MapRows*.5f*fabsf(p.uy));
        Box view{900000+int(floorf((p.x-rx)/dx))-2,4710000+int(floorf((p.y-ry)/dy))-2,
                 900000+int(ceilf((p.x+rx)/dx))+2,4710000+int(ceilf((p.y+ry)/dy))+2};
        CardInk stencil{mask.get(),{}};stencil.clear();SheetInk ink{stencil};unsigned emitted=0;
        auto line=[&](const r::Edge& e){if((e.flags&7)>1 && p.scale>=12)return;
            ink.segment(p.pixel(point(e.a.x,e.a.y)),p.pixel(point(e.b.x,e.b.y)),(e.flags&7)>1?1:3,(e.flags&8) && p.scale<25);++emitted;};
        auto patch=[&](Box b,const uint8_t* bits){auto origin=p.pixel(point(b.w,b.s));int cell=(b.e-b.w)/32;
            field::V u{dx*cell*p.uy/p.scale,-dx*cell*p.ux/p.scale},v{-dy*cell*p.ux/p.scale,-dy*cell*p.uy/p.scale};
            for(int j=0;j<32;++j){uint32_t row=val<uint32_t>(bits+j*4);for(;row;row&=row-1){int i=__builtin_ctz(row);quad(ink,origin+u*i+v*j,u,v);}}
            ++emitted;};
        auto status=reader->viewport(rd,view,540,MapRows,9000,512,level,line,patch);pages=reader->reads;reader->remove();
        if(status!=r::Result::Ok || !emitted)return 0; // Keep a partial or corrupt page out of the basemap.
        static_assert(MapRows%8==0);constexpr int stride=field::Stride;
        for(int col=0;col<540;++col)for(int j=0;j<MapRows/8;++j){int k=col*stride+j;unsigned b=mask.get()[k],halo=b|(b>>1)|(b<<1);
            if(j)halo|=unsigned(mask.get()[k-1])<<7;
            if(j+1<MapRows/8)halo|=mask.get()[k+1]>>7;
            if(col)halo|=mask.get()[k-stride];
            if(col<539)halo|=mask.get()[k+stride];
            base.fb[k]=(base.fb[k]&~halo)|b;}
        return emitted;
    }
};
}
