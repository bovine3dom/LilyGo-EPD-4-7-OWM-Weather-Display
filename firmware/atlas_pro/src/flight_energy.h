// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
#include "rail_display.h"
#include "connection_cloud.h"
#include "../../../tools/ridebook/energy_score.hpp"
namespace badge {
inline ridebook::TrackLaw forecastTracks(const MapEstimate& e,unsigned i,float s){
    auto& a=e.axes;
    if(a.local(i))return {{},{}};
    if(!a.trace || !a.other(i))return e.density()->platforms(s);
    auto& route=a.route(i);
    if(route.stop.count() && route.stop.chain()==s)return {route.stop,route.fix};
    return {route.tracks.at(s),route.fix};
}
// One projection for the live score and the recorded distribution.
// A host trial can vary the conditional footprint of a platform atom.
template<bool Packed=false,auto Tracks=forecastTracks,class Project,class Emit>
bool forecastPoints(const MapEstimate& e,Project project,Emit emit){
    auto& d=*e.density();
    unsigned rails=std::min(d.n,e.axes.area),used=0;
    if(rails>MapAxes::Rails || !ridebook::energyPoints(d,project,
        [&](unsigned i,float s){return Tracks(e,i,s);},
        [&](unsigned i,float x,float y,float w){++used;return emit(i,x,y,w);},32,rails))return false;
    if(rails==d.n)return true;
    if(rails+1!=d.n)return false;
    auto& a=d.paths[rails];
    auto point=[&](float x,float y,float p){
        return emit(rails,e.axes.station.x+x,e.axes.station.y+y,p*(a.mass/d.total));
    };
    if(used+144<=192)return connectionCloud<12,Packed>(a.sigma,point);
    if(used+36<=192)return connectionCloud<6,Packed>(a.sigma,point);
    return (rail_limits::variant || used+16<=512) && connectionCloud<4,Packed>(a.sigma,point);
}
// Type 18. Freeze map points before the receiver update. The pointers
// in MapEstimate can change as soon as the application accepts the fix.
class FlightEnergy {
    using Cloud=ridebook::EnergyCloud<512>;
    Cloud cloud;
    Cloud::Sums sums;
    field::V raw;
    float sigma=0;
public:
    FlightRow row;
    bool pending=false;
    template<class Project>
    void start(FlightRow base,const MapEstimate& e,field::V observation,float uncertainty,Project project){
        pending=true;row=base;sums={};raw=observation;sigma=uncertainty;
        row.flags|=(e.queried?32:0)|(e.axes.trace?64:0)|(e.scheduleOnly?128:0);
        row.planned=std::min(e.train.reports,32767u);
        row.predicted=std::min(e.train.views,32767u);
        row.speed=-1;
        if(!e.visible() || e.density()->partial || !(sigma>0 && sigma<255))return;
        row.sigma=lroundf(sigma);
        if(cloud.freezePoints([&](auto emit){
            return forecastPoints(e,[&](unsigned i,float s){
                return e.axes.trace?e.axes.at(i,s).p:project(s);
            },emit);
        }))row.speed=cloud.size();
    }
    bool step(){
        if(!pending)return false;
        ridebook::EnergyScore score;
        if(row.speed>0 && !cloud.step(sums,raw.x,raw.y,sigma,score))return false;
        pending=false;
        if(score.valid()){
            // Store centimetres. A panel boundary or a later service
            // choice cannot move the points of this frozen forecast.
            row.x=lroundf(score.observed*100);row.y=lroundf(score.raw*100);
            row.chain=lroundf(score.spread*100);row.prior=lroundf(score.predictiveSpread*100);
            row.flags|=16;
        }
        return true;
    }
};
}
