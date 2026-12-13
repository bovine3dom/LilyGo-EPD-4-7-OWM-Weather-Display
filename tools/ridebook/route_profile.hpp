// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_radio.hpp"
#include "route_card.hpp"

namespace ridebook::sd {
// A selected card path always increases in the travel direction. Compile
// its posted limits and cover into the same inputs as a flash railway.
class RouteProfile {
    static constexpr unsigned Capacity=1024;
    RailPortals::End ends[Capacity];
    SpeedStrip::Knot knots[SpeedStrip::capacity(Capacity)];
    LineLimits limits;
    RailPortals cover;
public:
    using Scratch=SpeedStrip::Span[Capacity];
    const LineLimits* speeds()const{return limits.forward.count?&limits:nullptr;}
    const RailPortals& portals()const{return cover;}
    template<class Read> bool load(RouteCard& route,Read& read,const CurveLeg* legs,const Anchor* stops,
                                  unsigned n,Scratch& raw){
        return build(stops,n,raw,[&](unsigned j,auto emit){return route.profile(read,legs[j],emit);});
    }
    template<class Segments> bool build(const Anchor* stops,unsigned n,Scratch& raw,Segments segments){
        limits={};cover={};
        unsigned states=0,rates=0;bool mapped=false,posted=false;
        for(unsigned j=0;j+1<n;++j){
            if(!segments(j,[&](uint32_t cm,unsigned kmh,unsigned kind){
                auto end=stops[j].chain+cm*.01f;
                if(kind)mapped=true;
                if(kmh)posted=true;
                if(states<=Capacity){
                    if(states && ends[states-1].kind==kind)ends[states-1].chain=end;
                    else if(states<Capacity)ends[states++]={end,kind};
                    else ++states;
                }
                if(rates<=Capacity){
                    if(rates && raw[rates-1].forward==kmh)raw[rates-1].end=end;
                    else if(rates<Capacity)raw[rates++]={end,uint16_t(kmh),0};
                    else ++rates;
                }
            }))return false;
        }
        // A truncated strip would extend its last speed limit across
        // unrelated track. Use each layer only when it covers the run.
        if(mapped && states<=Capacity)cover.bind(ends,states);
        if(posted && rates<=Capacity)
            limits.forward.build(reinterpret_cast<const uint8_t*>(raw),rates,false,knots);
        return true;
    }
};
}
