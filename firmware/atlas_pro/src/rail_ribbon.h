// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "map_sheet.h"
#include "rail_display.h"
#include "../../../tools/ridebook/rail_density.hpp"

namespace badge {
#ifdef H752_ATLAS_PROFILE
struct RibbonTiming {
    uint32_t frames=0,worst=0,setup=0,paint=0,project=0,restore=0,paths=0,strokes=0;
};
inline RibbonTiming ribbonTiming;
#endif
// A single platform pixel can contain more mass than hundreds of
// approach pixels combined. Use a single cube-root scale for the whole
// map. Compare with cubed half-pixel thresholds to round on the S3.
inline int ribbonWidth(float relative){
    static constexpr auto limits=[](){
        std::array<float,17> a{};
        for(int i=0;i<17;++i){float u=(i+.5f)/17;a[i]=u*u*u;}
        return a;
    }();
    int lo=0,hi=17;
    while(lo<hi){
        int mid=(lo+hi)/2;
        if(relative>=limits[mid])lo=mid+1;else hi=mid;
    }
    return lo;
}
// Work in distance along the railway. At a hairpin, two nearby map pixels
// can have very different likelihoods. One common scale preserves relative peaks.
template<class Project> unsigned drawRibbon(uint8_t* dst,const uint8_t* clean,const Page& page,
        const LabelFrames& labels,bool detached,int rows,const ridebook::PositionDensity& d,float length,Project project,const MapAxes* axes=nullptr){
#ifdef H752_ATLAS_PROFILE
    uint32_t start=micros(),paint=0;
#endif
    std::memcpy(dst,clean,field::Plane);
    bool graph=axes && axes->trace,foot=axes && axes->onFoot;
    if(!d.n || (!graph && !foot && !(length>0)) || !(page.scale>0))return 0;
    // A station atom has a conditional distribution across the rails.
    // Remove it once from the longitudinal ribbon and give its mass
    // to the corresponding physical tracks below.
    struct Stop {ridebook::PlatformTracks tracks;float mass;unsigned path;};
    // At most two phase laws on each of the two supported alignments.
    constexpr unsigned Max=4*(ridebook::Timetable::MaxStations+1);
    Stop stops[Max];unsigned stopCount=0;
    float pixel=page.scale,peak=0;
    auto other=[&](unsigned i){return graph && axes->origin[i].id!=axes->origin[0].id;};
    for(unsigned i=0;i<(graph?d.n:1u);++i){
        auto add=[&](ridebook::PlatformTracks t){
            auto& p=d.paths[i];float s=t.chain();
            float mass=graph?p.mass*(p.below(s,true)-p.below(s))/d.total:d.atom(s);
            if(!(mass>0) || stopCount==Max)return;
            stops[stopCount++]={t,mass,i};
            ridebook::TrackLaw law(t,other(i)?axes->otherFix:d.crossFix);
            for(unsigned k=0;k<t.count();++k)peak=std::max(peak,mass*law.probability(k));
        };
        if(other(i)){
            axes->otherTracks.each(add);
            if(axes->otherStop.count())add(axes->otherStop);
        }else d.eachStop(add);
    }
    auto railMass=[&](float s){
        float lo=s-.5f*pixel,hi=s+.5f*pixel,m=d.probability(lo,hi);
        for(unsigned i=0;i<stopCount;++i){
            float at=stops[i].tracks.chain();
            if(lo<=at && at<hi)m-=stops[i].mass;
        }
        return std::max(0.f,m);
    };
    // Each graph branch has its own metre zero. Sum coincident cells on a
    // service line only; a parallel edge has a separate spatial support.
    auto branchMass=[&](unsigned i,float s){
        auto& p=d.paths[i];
        float lo=s-.5f*pixel,hi=s+.5f*pixel;
        float m=p.mass*(p.below(hi)-p.below(lo))/d.total;
        for(unsigned j=0;j<stopCount;++j)if(stops[j].path==i){
            float at=stops[j].tracks.chain();
            if(lo<=at && at<hi)m-=stops[j].mass;
        }
        return std::max(0.f,m);
    };
    for(unsigned i=0;i<d.n;++i)for(float s:d.paths[i].x)
        peak=std::max(peak,graph?branchMass(i,s):railMass(s));
    if(!(peak>0))return 0;
    CardInk c{dst,{}};SheetInk ink{c};
    unsigned strokes=0,n=0;
    // Restore only the part of each label that the ribbon can touch.
    int west=540,east=0,north=MapRows,south=0;
    auto include=[&](field::V xy){
        int x=int(xy.x),y=int(xy.y);
        // 17 pixels of mass, 5 of margin, plus rounding and the cross pen.
        west=std::min(west,x-26);east=std::max(east,x+27);
        north=std::min(north,y-26);south=std::max(south,y+27);
    };
    struct Slice {field::V xy,v;int16_t width;bool gap;} slices[96];
    // Paint each colour across successive slices. A white margin on one cross
    // section must stay outside the black fill of its neighbours.
#ifdef H752_ATLAS_PROFILE
    uint32_t prepared=micros();
#endif
    auto flush=[&](){
#ifdef H752_ATLAS_PROFILE
        uint32_t from=micros();
#endif
        for(unsigned pass=0;pass<4;++pass)for(unsigned j=0;j<n;++j){
            auto& x=slices[j];
            if(pass==3 && x.gap)continue;
            int half=pass==0?x.width+5:pass==1?x.width+3:pass==2?3:1;
            auto arm=x.v*float(half);
            ink.segment(x.xy-arm,x.xy+arm,3,0,pass&1);
        }
        n=0;
#ifdef H752_ATLAS_PROFILE
        paint+=micros()-from;
#endif
    };
    auto slice=[&](field::Pose pose,field::V z,float mass,unsigned path,float s){
        if(z.x< -30 || z.x>570 || z.y< -30 || z.y>rows+30)return;
        int width=ribbonWidth(mass/peak);
        if(!width)return;
        field::V v{pose.d.x*page.ux+pose.d.y*page.uy,pose.d.x*page.uy-pose.d.y*page.ux};
        // Keep both probability flanks continuous. Break only the
        // centre rail under cover. Anchor the dashes to track distance
        // so that a moving posterior cannot slide them along the map.
        bool gap=axes && axes->cover[path] && (int(s/pixel)&15)>=9 &&
            axes->cover[path]->at(axes->line,s).kind==ridebook::RailPortals::Bore;
        include(z);slices[n++]={z,v,int16_t(width),gap};if(n==96)flush();
        ++strokes;
    };
    if(graph){
        for(unsigned i=d.n;i--;){
            auto& p=d.paths[i];float extent=p.high-p.low;
            int steps=std::clamp(int(ceilf(extent/(pixel*.85f))),1,2048);
            field::TraceSpan span;
            for(int j=0;j<=steps;++j){
                float s=p.low+extent*(float(j)/steps);
                auto pose=axes->sweep?axes->sweep(axes->graph,axes->origin[i],s,span):axes->at(i,s);
                slice(pose,page.pixel(pose.p),branchMass(i,s),i,s);
            }
        }
    }else if(foot){
        // 68% and 95% contours of an isotropic pedestrian fix, in map metres.
        west=north=0;east=540;south=MapRows;
        auto centre=page.pixel(axes->station);
        for(float quantile:{1.51f,2.448f}){
            float r=d.paths[0].sigma*quantile/pixel;
            if(r>field::norm(centre-field::V{270,450})+600)continue;
            for(int pass=0;pass<2;++pass){
                auto last=centre+field::V{r,0};
                for(int j=1;j<=48;++j){
                    float a=j*.130899694f;
                    auto pt=centre+field::V{cosf(a)*r,sinf(a)*r};
                    ink.segment(last,pt,pass?1:3,0,pass);last=pt;
                }
            }
            ++strokes;
        }
    }
    // Visit the union of the supported pixels once. Jump over empty stretches,
    // including the off-screen part of a long approach. Bound the work on winding lines.
    float left=graph || foot?length:0;
    // A clipped service can start partway along a platform. Include the
    // mapped approach in either direction, on the same axis as its marker.
    if(!graph && !foot)for(unsigned i=0;i<d.n;++i){
        left=std::min(left,d.paths[i].low-.5f*pixel);
        length=std::max(length,d.paths[i].high+.5f*pixel);
    }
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
            slice(pose,z,railMass(s),0,s);
        }
        left=b;
    }
    flush();
    // Draw the discrete supports along the platform axes. Paint every
    // halo before the cores so that close parallels survive at high zoom.
    for(unsigned pass=0;pass<2;++pass)for(unsigned j=0;j<stopCount;++j){
        auto t=stops[j].tracks;ridebook::TrackLaw law(t,other(stops[j].path)?axes->otherFix:d.crossFix);
        field::V axis{t.ny()*page.uy+t.nx()*page.ux,t.nx()*page.uy-t.ny()*page.ux};
        for(unsigned k=0;k<t.count();++k){
            auto pt=t.point(k);auto z=page.pixel({pt.east,pt.north});
            if(z.x< -20 || z.x>560 || z.y< -20 || z.y>rows+20)continue;
            int width=ribbonWidth(stops[j].mass*law.probability(k)/peak);if(!width)continue;
            include(z);auto arm=axis*float(width+1-pass);ink.segment(z-arm,z+arm,pass?1:3,0,pass);
            strokes+=pass;
        }
    }
    if(!strokes)return 0;
#ifdef H752_ATLAS_PROFILE
    uint32_t finished=micros();
#endif
    // Restore exact bits around text, controls and both footer layouts.
    auto restore=[&](int x,int y,int w,int h){
        if(y/8*8>=south || (y+h+7)/8*8<=north)return;
        int top=y/8,n=(y+h+7)/8-top;
        int limit=std::min(x+w,east);
        for(int i=std::max(x,west);i<limit;++i){int off=(539-i)*field::Stride+top;std::memcpy(dst+off,clean+off,n);}
    };
    for(unsigned i=0;i<labels.n;++i){auto r=labels.rects[i];restore(r.x,r.y,r.w,r.h);}
    if(detached)restore(Locate.x,Locate.y,Locate.w,Locate.h);
    restore(0,0,130,32);restore(0,rows,540,960-rows);
#ifdef H752_ATLAS_PROFILE
    uint32_t duration=micros()-start;
    if(duration>ribbonTiming.worst)ribbonTiming={ribbonTiming.frames,duration,prepared-start,paint,
        finished-prepared-paint,duration-(finished-start),d.n,strokes};
    ++ribbonTiming.frames;
#endif
    return strokes;
}
}
