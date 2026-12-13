// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "map_sheet.h"
#include "rail_sketch.h"
#include "../../../tools/field_atlas/rail_tiles.hpp"
#include <new>
namespace badge {
class CardTracks:private card::RailChart {
    using Reader=field::tiles::RailTiles;using Box=field::tiles::Box;
    MapBuf<Reader> reader;MapBuf<uint8_t> mask;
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
        int pen=p.scale<85?3:p.scale<160?2:1;
        auto line=[&](const r::Edge& e){if((e.flags&7)>1 && p.scale>=12)return;
            ink.segment(p.pixel(point(e.a.x,e.a.y)),p.pixel(point(e.b.x,e.b.y)),(e.flags&7)>1?1:pen,(e.flags&8) && p.scale<25);++emitted;};
        // Give dense station views enough room for the original vectors. At country
        // scales skip the detail directory and choose the grid by metres per pixel.
        constexpr unsigned MaxEdges=36000; // 864 kB of source records before page rounding.
        auto status=p.scale<125?reader->detail(rd,view,MaxEdges,line):r::Result::TooWide;
        if(status==r::Result::TooWide){
            level=p.scale<card::RailSketch::CoarseScale?0:1;
            card::RailSketch s;
            if(s.begin(view,level)){
                status=reader->overview(rd,view,level,s.Cols*s.Rows,[&](Box b,const uint8_t* bits){s.put(b,bits);++emitted;});
                if(status==r::Result::Ok)s.strokes([&](field::V a,field::V b){ink.segment(p.pixel(a),p.pixel(b),pen);});
            }
        }
        pages=reader->reads;reader->remove();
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
