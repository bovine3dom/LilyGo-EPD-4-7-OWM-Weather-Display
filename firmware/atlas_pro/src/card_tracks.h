// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "map_sheet.h"
#include "map_scroll.h"
#include "rail_sketch.h"
#include "../../../tools/field_atlas/rail_tiles.hpp"
#include <new>
namespace badge {
class CardTracks:private card::RailChart {
    using Reader=field::tiles::RailTiles;using Box=field::tiles::Box;
    MapBuf<Reader> reader;MapBuf<uint8_t> mask;

    // Keep only strokes that touched the source display. A pinch can then sample
    // the background and project the railway independently, with SPI off.
    struct Stroke {field::V a,b;uint8_t flags;};
    static constexpr unsigned Block=2048,Blocks=32;
    MapBuf<Stroke> saved[Blocks];MapBuf<uint8_t> ground;
    MapBuf<GroundIndex> blanks;
    Page source{};unsigned count=0;
    bool remember(field::V a,field::V b,uint8_t flags){
        if(count==Block*Blocks)return false;
        auto& chunk=saved[count/Block];
        if(!chunk)chunk.reset((Stroke*)ps_malloc(Block*sizeof(Stroke)));
        if(!chunk)return false;
        new(chunk.get()+count%Block) Stroke{a,b,flags};++count;return true;
    }
    // One reciprocal per projection. Keep the world-space endpoints for every pinch.
    struct Projection {
        const Page& p;float inverse;
        explicit Projection(const Page& camera):p(camera),inverse(1.f/camera.scale){}
        __attribute__((always_inline)) field::V pixel(field::V w)const{
            float x=w.x-p.x,y=w.y-p.y;
            return {270+(x*p.uy-y*p.ux)*inverse,MapRows*.5f-(x*p.ux+y*p.uy)*inverse};
        }
    };
    __attribute__((always_inline)) static bool stroke(SheetInk& ink,const Projection& view,field::V a,field::V b,uint8_t flags){
        auto& p=view.p;
        bool local=(flags&7)>1;
        if(local && p.scale>=12)return false;
        auto u=view.pixel(a),v=view.pixel(b);
        int pen=local?1:p.scale<85?3:p.scale<160?2:1;
        bool dash=(flags&8) && p.scale<25;
        if(!dash && ink.interior(u,v,pen,true))return true;
        if((u.x<-2 && v.x<-2) || (u.x>541 && v.x>541) ||
           (u.y<-2 && v.y<-2) || (u.y>MapRows+1 && v.y>MapRows+1))return false;
        ink.clipped(u,v,pen,dash,true);return true;
    }
    __attribute__((optimize("O3"))) void project(SheetInk& ink,const Page& p)const{
        Projection transform(p);
        for(unsigned j=0;j<count;j+=Block){
            auto next=saved[j/Block].get();
            auto stop=next+std::min(Block,count-j);
            for(;next<stop;++next)stroke(ink,transform,next->a,next->b,next->flags);
        }
    }
    __attribute__((optimize("O3"))) void blend(CardInk& base,const uint8_t* bits)const{
        // Four packed bytes share the same horizontal neighbours. S3 stores
        // bytes little endian; the panel stores each vertical byte MSB first.
        static_assert(MapRows%8==0);constexpr int stride=field::Stride;
        auto packed32=[](const uint8_t* p){uint32_t v;memcpy(&v,p,4);return v;};
        for(int col=0;col<540;++col)for(int j=0;j<MapRows/8;j+=4){
            int k=col*stride+j;
            auto p=bits+k;
            uint32_t b=packed32(p),halo=b;
            if(col)halo|=packed32(p-stride);
            if(col<539)halo|=packed32(p+stride);
            if(!halo && (!j || !(p[-1]&1)) && (j+4>=MapRows/8 || !(p[4]&128)))continue;
            halo|=((b>>1)&0x7f7f7f7f)|((b<<1)&0xfefefefe);
            halo|=((b&0x00010101)<<15)|((b&0x80808000)>>15);
            if(j)halo|=unsigned(p[-1]&1)<<7;
            if(j+4<MapRows/8)halo|=unsigned(p[4]>>7)<<24;
            auto d=base.fb+k;uint32_t ink=(packed32(d)&~halo)|b;
            memcpy(d,&ink,std::min(4,MapRows/8-j));
        }
    }
    // The application cache carries two small-scale layers traced from OSM
    // ways. Each chain starts in signed chart kilometres and has byte deltas.
    template<class Line> static bool chains(Part data,bool main,Line line){
        if(data.len<4)return false;
        size_t local=val<uint32_t>(data.p);
        if(!local || local>=data.len-4)return false;
        auto at=data.p+4+(main?local:0);
        auto end=data.p+(main?data.len:4+local);
        while(at<end){
            unsigned count=*at++;
            if(!count || size_t(end-at)<4+2*count)return false;
            int x=val<int16_t>(at),y=val<int16_t>(at+2);at+=4;
            field::V a{x*1000.f,y*1000.f};
            for(unsigned i=0;i<count;++i){
                x+=int8_t(*at++);y+=int8_t(*at++);
                field::V b{x*1000.f,y*1000.f};
                line(a,b);a=b;
            }
        }
        return true;
    }
public:
    static constexpr float RegionalAt=1400,MainAt=4200;
    int level=-1;unsigned pages=0;
    void forget(){count=0;}
#ifdef H752_ATLAS_PROFILE
    mutable uint32_t groundUs=0,penUs=0,haloUs=0;
    mutable bool dual=true,internal=true;
    unsigned coverage()const{return blanks?blanks->filled:0;}
#endif
    unsigned strokes()const{return count;}
    uint32_t checksum()const{return mask?mapCrc(mask.get(),field::Plane):0;}
    // Straight drags preserve the captured labels. Pinches and twists use the
    // clean terrain and last complete set of strokes until the release redraw.
    bool preview(const ScrollSheet& sheet,CardInk& base,const Page& p,int rows,bool spare=true)const{
        if(sheet.translate(base.fb,p,rows))return true;
        const auto& from=sheet.page;
        if(!count || from.x!=source.x || from.y!=source.y || from.scale!=source.scale ||
           from.ux!=source.ux || from.uy!=source.uy)return sheet.transform(base.fb,p,rows);
#ifdef H752_ATLAS_PROFILE
        uint32_t start=micros();
#endif
        static GroundPass background;
#ifdef H752_ATLAS_PROFILE
        bool split=spare && dual;
#else
        bool split=spare;
#endif
        background.start(sheet,base.fb,p,rows,ground.get(),blanks.get(),split);
#ifdef H752_ATLAS_PROFILE
        uint32_t projected=micros();groundUs=projected-start;
#endif
        MapBuf<uint8_t> temporary;
#ifdef ARDUINO_ARCH_ESP32
        constexpr unsigned ram=MALLOC_CAP_8BIT|MALLOC_CAP_INTERNAL;
#ifdef H752_ATLAS_PROFILE
        if(internal)
#endif
        if(heap_caps_get_free_size(ram)>=field::Plane+56*1024)
            temporary.reset((uint8_t*)heap_caps_malloc(field::Plane,ram));
#endif
        CardInk stencil{temporary?temporary.get():mask.get(),{}};stencil.clear();SheetInk ink{stencil};
        project(ink,p);
#ifdef H752_ATLAS_PROFILE
        uint32_t painted=micros();penUs=painted-projected;
#endif
        if(!background.finish())return false;
#ifdef H752_ATLAS_PROFILE
        uint32_t complete=micros();groundUs+=complete-painted;
#endif
        blend(base,stencil.fb);SheetInk{base}.locator();
#ifdef H752_ATLAS_PROFILE
        haloUs=micros()-complete;
#endif
        return true;
    }
    template<class Read> unsigned draw(CardInk& base,const Page& p,uint32_t bytes,Read rd,bool capture=false,Part wide={}){
        namespace r=field::tiles;
        forget();
        if(!reader){void* mem=ps_malloc(sizeof(Reader));if(mem)reader.reset(new(mem) Reader);}
        if(!mask)mask.reset((uint8_t*)ps_malloc(field::Plane));
        bool useChains=wide.p && p.scale>=RegionalAt;
        pages=0;level=-1;if(!mask || (!useChains && (!reader || !reader->open(rd,bytes))))return 0;
        float rx=p.scale*(270*fabsf(p.uy)+MapRows*.5f*fabsf(p.ux)),ry=p.scale*(270*fabsf(p.ux)+MapRows*.5f*fabsf(p.uy));
        Box view{900000+int(floorf((p.x-rx)/dx))-2,4710000+int(floorf((p.y-ry)/dy))-2,
                 900000+int(ceilf((p.x+rx)/dx))+2,4710000+int(ceilf((p.y+ry)/dy))+2};
        CardInk stencil{mask.get(),{}};stencil.clear();SheetInk ink{stencil};unsigned emitted=0;
        Projection transform(p);
        auto paint=[&](field::V a,field::V b,uint8_t flags=0){
            if(stroke(ink,transform,a,b,flags)){
                if(useChains)++emitted;
                if(capture)capture=remember(a,b,flags);
            }
        };
        auto line=[&](const r::Edge& e){
            paint(point(e.a.x,e.a.y),point(e.b.x,e.b.y),e.flags);++emitted;
        };
        // Give dense station views enough room for the original vectors. At country
        // scales skip the detail directory and choose the grid by metres per pixel.
        constexpr unsigned MaxEdges=36000; // 864 kB of source records before page rounding.
        auto status=r::Result::Ok;
        if(useChains){
            level=p.scale>=MainAt?5:4;
            if(!chains(wide,level==5,paint))status=r::Result::Invalid;
        }else{
            status=p.scale<125?reader->detail(rd,view,MaxEdges,line):r::Result::TooWide;
            if(status==r::Result::TooWide){
                // The coarsest mask saturates in dense networks. Clip the
                // workspace to the source and keep the finer grid when it fits.
                auto bounds=reader->extent();
                view={std::max(view.w,bounds.w),std::max(view.s,bounds.s),
                      std::min(view.e,bounds.e),std::min(view.n,bounds.n)};
                card::RailSketch s;
                level=std::min(2,card::RailSketch::gridLevel(p.scale));
                if(s.begin(view,level) || (level==2 && s.begin(view,++level))){
                    status=reader->overview(rd,view,level,s.Cols*s.Rows,[&](Box b,const uint8_t* bits){s.put(b,bits);++emitted;});
                    if(status==r::Result::Ok)s.strokes(paint);
                }
            }
            pages=reader->reads;reader->remove();
        }
        if(status!=r::Result::Ok || !emitted){forget();return 0;}
        if(capture && count && !ground)ground.reset((uint8_t*)ps_malloc(field::Plane));
        if(capture && count && ground){
            source=p;memcpy(ground.get(),base.fb,field::Plane);
            if(!blanks){auto mem=ps_malloc(sizeof(GroundIndex));if(mem)blanks.reset(new(mem) GroundIndex);}
            if(blanks)blanks->build(ground.get());
        }else forget();
        blend(base,mask.get());return emitted;
    }
};
}
