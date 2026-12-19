// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_fusion.h"
#include "connection.h"
#include "range_record.h"

namespace badge::card {
// Keep complete epochs, including their original tick, while the rider or
// automatic search identifies the service. One geometry pass per UI tick.
class RangeBank {
    using Piece=phone::RangePiece;
    using Observation=Piece::Observation;
    static constexpr unsigned Slots=64,Channels=384;
    struct Entry {
        int64_t stamp;
        uint32_t at,nearest,request;
        unsigned start,n;
        float gap=0;
        unsigned through=0;
    } history[Slots];
    Observation channels[Channels];
    unsigned head=0,count=0,tail=0,used=0,next=0;
    unsigned generation=UINT32_MAX,blocked=0,width=0;
    // A timetable reload invalidates rail geometry only. Keep the
    // independent plane cursor so that an epoch conditions each branch
    // once, including pairs received before the first matching service.
    phone::CodeHistory applied,areaApplied;
    unsigned areaNext=0;
    // Playback can cross both a card read boundary and a display frame.
    Observation partial[phone::RangeRecord::Epoch::Limit];
    Piece group;
    Entry& entry(unsigned i){return history[(head+i)%Slots];}
public:
    phone::PhoneFusion filter;
    unsigned evicted=0;
    void clear(){
        head=count=tail=used=next=areaNext=evicted=0;generation=UINT32_MAX;group.count=0;
        applied={};areaApplied={};blocked=0;
    }
    bool keep(int64_t stamp,uint32_t at,uint32_t nearest,const Observation* rows,unsigned n,uint32_t request=0){
        if(n<2 || n>phone::RangeRecord::Epoch::Limit || !nearest || !applied.gap(stamp))return false;
        for(unsigned i=0;i<count;++i)if(entry(i).stamp==stamp)return false;
        while(count==Slots || used+n>Channels){
            used-=entry(0).n;head=(head+1)%Slots;--count;
            if(!next && !areaNext)++evicted;
            if(next)--next;
            if(areaNext)--areaNext;
        }
        entry(count++)={stamp,at,nearest,request,tail,n};
        for(unsigned i=0;i<n;++i){channels[tail]=rows[i];tail=(tail+1)%Channels;}
        used+=n;return true;
    }
    bool take(const Piece& p){
        if(!p.count || p.count>phone::RangeRecord::Epoch::Limit || p.index>=p.count)return false;
        if(!p.index)group=p;
        if(group.utcMs!=p.utcMs || group.at!=p.at || group.count!=p.count || group.index!=p.index){
            group.count=0;return false;
        }
        partial[p.index]=p.channel;
        if(++group.index<p.count)return false;
        group.count=0;return keep(p.utcMs,p.at,p.nearest,partial,p.count);
    }
    // The corresponding phone solution can arrive while a pair waits
    // for the timetable. The network provider has a separate error source.
    void solution(int64_t stamp){
        for(unsigned i=0;i<count;++i){
            auto& e=entry(i);e.nearest=uint32_t(std::min<int64_t>(e.nearest,std::llabs(e.stamp-stamp)));
        }
    }
    bool condition(CardPassage& path,Connection& connection,bool pinned){
        if(!count)return false;
        if(generation!=path.generation()){
            next=0;generation=path.generation();applied={};blocked=0;
            for(unsigned i=0;i<count;++i)entry(i).through=0;
        }else if(width<path.branches()){
            // Use each old epoch on the added clocks with its original
            // correlation interval. Preserve the rail and area histories.
            next=0;blocked=0;
        }
        width=path.branches();
        bool train=!connection.active && path.ready() && next<count && (!blocked || blocked!=path.revision());
        bool area=!pinned && connection.located && areaNext<count;
        if(!train && !area)return false;
        auto& e=entry(train?next:areaNext);auto& panel=filter.panel;
        if(train && next!=areaNext)area=false;
        if(!e.nearest){next+=train;areaNext+=area;return false;}
        panel.n=panel.predictions=0;ridebook::pixel::RangePanel::Reference ref;
        for(unsigned i=0;i<e.n;++i)panel.add(channels[(e.start+i)%Channels],ref);
        if(panel.n<2){next+=train;areaNext+=area;return false;}
        bool usedArea=false;
        if(area){
            ++areaNext;
            float weight=panel.noise.weight(areaApplied.gap(e.stamp),e.nearest);
            usedArea=weight>0 && connection.condition(e.at,panel.n,[&](field::V p){
                auto site=ridebook::pixel::ecef(RailChart::latitude(p),RailChart::longitude(p),filter.unknownM);
                // The rider can face and move in any direction. Use the
                // code differences and integrate the shared height error.
                return exp(-weight*panel.cost(site,{},filter.unknownSigma,{},false));
            });
            if(usedArea)areaApplied.applied(e.stamp);
        }
        if(!train)return usedArea;
        float gap=e.through?e.gap:applied.gap(e.stamp);
        if(!gap || e.through>=width){++next;return usedArea;}
        if(!filter.ranges(path,e.at,gap,e.nearest,e.request,e.stamp,e.through)){
            if(e.through)++next;
            else blocked=path.revision();
            return usedArea;
        }
        if(!e.through)applied.applied(e.stamp);
        e.gap=gap;e.through=width;++next;blocked=0;return true;
    }
};
}
