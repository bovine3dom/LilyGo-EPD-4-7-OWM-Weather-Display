// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "swiss_map.h"
#include "../../../tools/ridebook/rail_density.hpp"

namespace badge {
// A single platform pixel can contain more mass than hundreds of
// approach pixels combined. Use a single cube-root scale for the whole
// map. Compare with cubed half-pixel thresholds to round on the S3.
inline int ribbonWidth(float relative){
    int lo=0,hi=17;
    while(lo<hi){
        int mid=(lo+hi)/2;
        float limit=(mid+.5f)/17;
        if(relative>=limit*limit*limit)lo=mid+1;else hi=mid;
    }
    return lo;
}
// Work in distance along the railway. At a hairpin, two nearby map pixels
// can have very different likelihoods. One common scale preserves relative peaks.
template<class Project> unsigned drawRibbon(uint8_t* dst,const uint8_t* clean,const Page& page,
        const LabelFrames& labels,bool detached,int rows,const ridebook::PositionDensity& d,float length,Project project){
    std::memcpy(dst,clean,field::Plane);
    if(!(length>0) || !(page.scale>0))return 0;
    float pixel=page.scale,peak=d.peak(pixel);
    if(!(peak>0))return 0;
    CardInk c{dst,{}};SheetInk ink{c};
    unsigned strokes=0,n=0;
    struct Slice {field::V xy,v;int width;} slices[96];
    // Paint each colour across successive slices. A white margin on one cross
    // section must stay outside the black fill of its neighbours.
    auto flush=[&](){
        for(unsigned pass=0;pass<4;++pass)for(unsigned j=0;j<n;++j){
            auto& x=slices[j];int half=pass==0?x.width+5:pass==1?x.width+3:pass==2?3:1;
            auto arm=x.v*float(half);
            ink.segment(x.xy-arm,x.xy+arm,3,0,pass&1);
        }
        n=0;
    };
    // Visit the union of the supported pixels once. Jump over empty stretches,
    // including the off-screen part of a long approach. Bound the work on winding lines.
    float left=0;
    while(left<length){
        float a=length,b=left;
        for(unsigned i=0;i<d.n;++i){auto& p=d.paths[i];
            if(p.high+.5f*pixel>left)a=std::min(a,std::max(left,p.low-.5f*pixel));}
        if(a>=length)break;
        for(unsigned i=0;i<d.n;++i){auto& p=d.paths[i];
            if(p.low-.5f*pixel<=a)b=std::max(b,std::min(length,p.high+.5f*pixel));}
        if(b<=left)break;
        float step=std::min(page.scale*.85f,(b-a)/8.f);
        step=std::max({.125f,step,(b-a)/4096.f});
        for(float s=a;s<=b;s+=step){
            auto pose=project(s);auto z=page.pixel(pose.p);
            float outside=std::max(fabsf(z.x-270)-270,fabsf(z.y-rows*.5f)-rows*.5f);
            if(outside>30){s+=(outside-26)*page.scale*.85f;continue;}
            int width=ribbonWidth(d.density(s,pixel)/peak);
            if(width<=0)continue;
            // Normal to the track in portrait screen space. A white keyline
            // separates the two wings from relief, and keeps the central rail visible.
            field::V v{pose.d.x*page.ux+pose.d.y*page.uy,pose.d.x*page.uy-pose.d.y*page.ux};
            slices[n++]={z,v,width};if(n==96)flush();
            ++strokes;
        }
        left=b;
    }
    if(!strokes)return 0;
    flush();
    // Restore exact bits around text, controls and both footer layouts.
    auto restore=[&](int x,int y,int w,int h){
        int top=y/8,n=(y+h+7)/8-top;
        for(int i=x;i<x+w;++i){int off=(539-i)*field::Stride+top;std::memcpy(dst+off,clean+off,n);}
    };
    for(unsigned i=0;i<labels.n;++i){auto r=labels.rects[i];restore(r.x,r.y,r.w,r.h);}
    if(detached)restore(Locate.x,Locate.y,Locate.w,Locate.h);
    restore(0,0,130,32);restore(0,rows,540,960-rows);
    return strokes;
}
}
