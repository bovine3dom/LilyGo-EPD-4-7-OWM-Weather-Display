// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "assist_value.h"
#include "flight_energy.h"
#include "card_chart.h"

namespace badge::phone {
inline float eastScale(field::V p){return cosf(float(card::RailChart::latitude(p))*.01745329252f)/.680720869f;}
// Integrate exactly the map projection used by the flight recorder, including
// both service clocks, local rails, platforms and the between-trains grid.
inline Prediction prediction(const MapEstimate& e,Prediction* paths=nullptr){
    Prediction p;
    if(!e.visible() || (!e.axes.trace && e.axes.area!=0))return p;
    auto& d=*e.density();auto centre=e.pose.p;float east=eastScale(centre);
    if(!forecastPoints(e,[&](unsigned j,float s){return e.axes.at(j,s).p;},
        [&](unsigned j,float x,float y,float weight){
            x=(x-centre.x)*east;y-=centre.y;
            p.add(x,y,weight);
            if(paths)paths[j].add(x,y,weight);
            return true;
        }))return {};
    p.finish();
    for(unsigned j=0;j<d.n;++j){
        auto& path=d.paths[j];float w=path.mass/d.total;
        p.waiting+=w*path.atStop;
        for(unsigned k=0;k<j;++k)if(!e.axes.same(j,k))p.ambiguity+=2*w*(d.paths[k].mass/d.total);
    }
    if(e.train.point.ok && std::isfinite(e.train.meanSpeed)){
        p.speed=e.train.meanSpeed;p.velocitySigma=e.train.speedSpread;
    }
    return p;
}
inline float surprise(const MapEstimate& prior,field::V observed,float sigma,float speed){
    if(!prior.visible())return NAN;
    auto offset=observed-prior.pose.p;offset.x*=eastScale(prior.pose.p);
    Prediction paths[MapAxes::Slots];
    auto p=prediction(prior,paths);
    if(!(p.mass>0))return NAN;
    float location=Prediction::disagreement(paths,prior.density()->n,offset.x,offset.y,sigma);
    float velocity=p.surprise(p.x,p.y,sigma,speed);
    return std::max(location,velocity);
}
}
