// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "swiss_map.h"
#include "trial_screen.h"
#include <optional>

namespace badge {
struct TrialFrame {bool base=false,paint=false;uint32_t drawMs=0;bool fix=false;uint32_t projection=0;};
struct TrialMap {
    unsigned phase=UINT32_MAX,lastTick=UINT32_MAX,lastSlot=UINT32_MAX;int priorShift=0;
    Page page{};std::optional<field::Marker> marker;field::Pose predicted{};
    std::optional<field::Tracker<Book>> filter;unsigned lastSecond=UINT32_MAX;field::Pose estimate{};
    void reset(){phase=lastSecond=UINT32_MAX;marker.reset();filter.reset();}
    template<class Clock> TrialFrame update(const Book& book,const SwissGraph& graph,CardInk& background,
                                            uint8_t* fb,unsigned step,uint32_t age,Clock clock){
        const auto load=trial::Plan[step];const auto& cfg=trial::Settings[load];
        bool first=step!=phase;unsigned rate=cfg.hz==25?25:10,tick=age/(1000/rate);
        if(!first && tick==lastTick)return {};
        phase=step;lastTick=tick;Location l;
        predicted=book.replay(float(tick)/rate,l); // same timestamp gives the same pose at every scale
        bool fix=false;uint32_t projection=0;
        if(load==trial::Filter){
            if(first){filter.emplace(book);lastSecond=UINT32_MAX;}
            unsigned sec=tick/10;
            if(sec!=lastSecond && (sec<25 || sec>=40)){ // Fixed 15 s tunnel and repeatable lateral noise.
                auto at=book.replay(float(sec),l);auto side=field::V{at.d.y,-at.d.x};
                filter->update({float(sec),at.p+side*float(int((sec*17)%19)-9),at.d*at.v,7,true,at.v});fix=true;
            }
            lastSecond=sec;estimate=filter->predict(tick*.1f);
            projection=(uint32_t(lroundf(estimate.p.x))*31u^uint32_t(lroundf(estimate.p.y))*17u^uint32_t(estimate.state))|1u;
        }
        int shift=trial::panShift(load,tick);bool baseChange=first || shift!=priorShift;
        uint32_t drawMs=0;
        if(baseChange){
            uint32_t start=clock();auto a=book.replay(0,l),b=book.replay(60,l),m=book.replay(30,l);
            auto d=b.p-a.p;d=d*(1/field::norm(d));auto centre=m.p+d*float(shift);
            page={int32_t(lroundf(centre.x)),int32_t(lroundf(centre.y)),cfg.metres,d.x,d.y,0,0,0,0};
            drawSwiss(graph,background,page,false);
            for(int x=0;x<540;++x)std::memset(background.fb+x*field::Stride+840/8,0,(960-840)/8);
            trialBand(background,step);marker.emplace(background.fb,fb,840,540);
            drawMs=clock()-start;priorShift=shift;
        }
        unsigned slot=trial::paintSlot(tick,cfg.hz);
        if(!baseChange && lastSlot==slot)return {false,false,0,fix,projection};
        lastSlot=slot;
        auto p=slot==tick?predicted:book.replay(float(slot)/rate,l);auto xy=page.pixel(p.p);
        bool changed=marker->move(int(lroundf(xy.y)),539-int(lroundf(xy.x)),field::headingFor(page.panelDir(p.d)),false);
        return {baseChange,baseChange || (changed && cfg.submit),drawMs,fix,projection};
    }
};
}
