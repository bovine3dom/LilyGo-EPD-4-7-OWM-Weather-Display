// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_passage.h"
#include "flash_skyline.h"
#include "../../../tools/field_atlas/sky_tiles.hpp"

namespace badge::card {
// The card stores angles, not likelihoods. Flash and card horizons feed
// exactly the same observation law and the same trajectory cells.
class CardSkyline {
    using Panel=ridebook::RailView;
    struct Horizon {uint8_t angles[field::sky::Directions];};
    field::sky::Reader reader;
    Panel panels[2];
    Horizon horizons[2*Panel::Sites];
    float votes[2*Panel::Sites];
    MapBytes file;
    static uint32_t crc(const uint8_t* p,size_t n){return sd::crc32(p,n);}
    bool open(RideFiles f){
        if(!f.refs || !f.refs->sky.bytes || !f.open || !f.open(f.ctx,3,f.refs->sky,file) ||
           file.len!=f.refs->sky.bytes)return false;
        return reader.open(file.len,[&](unsigned at,void* p,unsigned n){return file.get(at,p,n);},crc);
    }
    unsigned lookup(field::V p,uint8_t* angles){
        using namespace field::sky;
        memset(angles,Unknown,Directions);
        Profile sample;
        auto get=[&](unsigned at,void* dst,unsigned n){return file.get(at,dst,n);};
        if(!(fabsf(p.x)<4000000 && fabsf(p.y)<4000000) ||
           !reader.lookup(lroundf(p.x/Step),lroundf(p.y/Step),sample,get,crc))return 0;
        memcpy(angles,sample.degrees,Directions);
        return std::count_if(angles,angles+Directions,[](uint8_t a){return a<=90;});
    }
public:
    unsigned sites=0,found=0,contrasts=0;
    template<class Clock,class Cancel>
    bool condition(CardPassage& path,const ridebook::RailRadio& rf,const FlashSkyline& scan,
                   uint32_t at,RideFiles files,Clock clock,Cancel cancel){
        sites=found=contrasts=0;
        bool needed[72]{},use[2]{};
        if(!path.ready() || !scan.rays(needed) || rf.line()!=0 || !rf.available(at))return false;
        for(unsigned i=0;i<path.branches();++i){
            auto& b=path.branch(i);auto& view=panels[i];
            if(b.query(at).valid() && view.freeze(b.fusion,b.tt,b.trip,b.anchor,at,rf,b.profile.portals(),
                                                   true,path.branches()>1)){
                use[i]=true;sites+=view.count;
            }
        }
        if(sites<2 || cancel() || !open(files))return false;
        unsigned n=0;
        for(unsigned i=0;i<path.branches();++i)if(use[i]){
            auto& view=panels[i];
            for(unsigned j=0;j<view.count;++j){
                if(cancel())return false;
                auto p=path.trace({int(i),1,0},view.chain[j]).p;
                votes[n]=0;found+=lookup(p,horizons[n++].angles)>0;
            }
        }
        if(found<2 || cancel())return false;
        contrasts=scan.contrast(horizons,n,votes);
        if(!contrasts)return false;
        uint32_t now=clock();bool changed=false;float gain[2]={};n=0;
        for(unsigned i=0;i<path.branches();++i)if(use[i]){
            auto& view=panels[i];auto& b=path.branch(i);auto& joint=b.trip.joint;
            std::copy_n(votes+n,view.count,view.vote);n+=view.count;
            auto p=joint.find(b.trip.selected);
            float old=p && joint.fix==b.anchor.fix.utc?p->logGain():0;
            if(!view.apply(b.tt,b.trip,b.anchor,now,rf))continue;
            changed=true;
            if(auto q=joint.find(b.trip.selected))gain[i]=q->logGain()-old;
        }
        if(changed)path.relativeLogGain(gain[0],gain[1],true);
        return changed;
    }
    // A recent receiver fix supplies a control, separate from inference.
    bool controls(FlashSkyline& scan,RideFiles files,field::V xy,CardPassage* path,float chain){
        if(!scan.n || !open(files))return false;
        scan.sites[0].valid=lookup(xy,scan.sites[0].angles);
        if(path && path->ready()){
            auto& b=path->active();int branch=&b==&path->branch(0)?0:1;
            for(unsigned i=1;i<=2;++i){
                float s=chain+(i==1?-2000:2000);
                if(s<0 || s>b.tt.anchors[b.tt.stations-1].chain)continue;
                auto a=b.profile.portals().at(0,s);
                if(a.kind!=ridebook::RailPortals::Open || s-a.lo<100 || a.hi-s<100)continue;
                auto q=path->trace({branch,1,0},s).p;
                scan.sites[i].valid=lookup(q,scan.sites[i].angles);
            }
        }
        return scan.score();
    }
};
}
