// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "map_camera.h"
namespace badge {
// Work in pixels of the displayed page. A forecast only selects a camera;
// the train, stops and density always come from the live solution.
inline float followMargin(field::V q){
    return std::min({q.x-82,458-q.x,q.y-240,814-q.y});
}
inline bool sameTransform(const Page& a,const Page& b){
    return a.x==b.x && a.y==b.y && a.scale==b.scale && a.ux==b.ux && a.uy==b.uy;
}
struct NextCamera {
    Page parent{},page{};
    uint32_t at=0;uint64_t route=0;
    static constexpr uint32_t Look=6500;
    bool current(uint32_t now,const Page& displayed,uint64_t key)const{
        return now-at<=Look+4000 && key==route && sameTransform(parent,displayed);
    }
    bool fits(const Page& ideal,field::V train)const{
        // Accept a slightly different framing, never a mixture of transforms.
        auto uv=page.pixel(train),centre=page.pixel({float(ideal.x),float(ideal.y)});
        return followMargin(uv)>65 && fabsf(centre.x-270)<=50 && fabsf(centre.y-MapRows*.5f)<=65 &&
            fabsf(ideal.scale-page.scale)<=.10f*page.scale && ideal.ux*page.ux+ideal.uy*page.uy>=.99f;
    }
    template<class Ahead>
    bool plan(const Page& source,field::Pose p,bool terrain,uint32_t now,uint64_t key,Ahead ahead){
        float margin=followMargin(source.pixel(p.p));
        if(!(p.v>2 && margin>=0 && margin<=12+9*p.v/source.scale))return false;
        field::Pose end,edge,beyond;
        if(!ahead(Look,end) || followMargin(source.pixel(end.p))>=0)return false;
        // Bisect on the railway rather than extrapolating across a bend.
        uint32_t lo=0,hi=Look;edge=end;
        for(int i=0;i<4;i++){
            uint32_t mid=(lo+hi)/2;field::Pose m;
            if(!ahead(mid,m))return false;
            if(followMargin(source.pixel(m.p))>=0)lo=mid;
            else{hi=mid;edge=m;}
        }
        if(hi<750 || !ahead(hi+25000,beyond))return false;
        parent=source;at=now;route=key;page=followPage(edge,beyond.p,terrain,&source);
        return true;
    }
};
}
