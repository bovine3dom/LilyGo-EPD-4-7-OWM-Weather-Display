// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_flight.h"
#include "rail_display.h"
#include "../../../tools/ridebook/energy_score.hpp"
namespace badge {
inline ridebook::TrackLaw forecastTracks(const MapEstimate& e,unsigned i,float s){
    auto& a=e.axes;
    if(a.local(i))return {{},{}};
    if(!a.trace || !a.other(i))return e.density()->platforms(s);
    if(a.otherStop.count() && a.otherStop.chain()==s)return {a.otherStop,a.otherFix};
    return {a.otherTracks.at(s),a.otherFix};
}
// Type 18. Freeze map points before the receiver update. The pointers
// in MapEstimate can change as soon as the application accepts the fix.
class FlightEnergy {
    using Cloud=ridebook::EnergyCloud<192>;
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
        if(!e.visible() || e.axes.onFoot || !(sigma>0 && sigma<255))return;
        row.sigma=lroundf(sigma);
        if(cloud.freezeTracks(*e.density(),[&](unsigned i,float s){
                return e.axes.trace?e.axes.at(i,s).p:project(s);
            },[&](unsigned i,float s){return forecastTracks(e,i,s);}))row.speed=cloud.size();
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
