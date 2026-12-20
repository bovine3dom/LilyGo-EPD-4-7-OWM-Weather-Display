// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_passage.h"
#include "phone_signals.h"
#include "../../../tools/ridebook/local_codes.hpp"

namespace badge::phone {
// Each observation is a likelihood over the existing journey, including
// station atoms, both departure phases and the resident route choices.
// No alternative phone position, clock anchor or simulated receiver fix.
class PhoneFusion {
    using Path=card::CardPassage;
    using Moment=ridebook::CellSpeeds::Moment;
    template<class Likelihood>
    static bool condition(Path& path,card::RouteAudit::Source source,card::RouteAudit::Stamp stamp,Likelihood likelihood,unsigned first=0){
        auto at=stamp.tick;
        float gain[Path::Limit]={};bool applied=false;
        for(unsigned k=first;k<path.branches();++k){
            auto& b=path.branch(k);
            auto a=ridebook::measuredAnchor(b.tt,b.trip,b.anchor,at);
            if(!a.fix.utc && !b.trip.fromCall())continue;
            // A code epoch can wait for an orbit while badge fixes continue.
            // Use the same retrospective motion model as a late phone fix.
            auto& h=b.trip.hint;
            auto origin=a.fix.utc?a.at:h.at+uint32_t(int64_t(h.observed)*1000-h.utcMs);
            auto tick=int32_t(at-origin)<0?origin:at;
            float lag=(tick-at)*.001f;
            auto q=b.query(tick);
            if(!q.valid())continue;
            auto speeds=b.fusion.velocities();
            if(!speeds)continue;
            ridebook::PositionFactor factor(0,1,path.positionNoise(true));
            auto& d=*q.density;
            bool valid=true;
            for(unsigned j=0;j<d.n;++j){
                auto& p=d.paths[j];
                if(!ridebook::sameRun(p.key,b.trip.selected)){valid=false;break;}
                if(p.alternate)factor.other=p.mass/d.total;
                for(int i=0;i<d.N;++i){
                    int cell=p.reverse?d.N-1-i:i;
                    auto speed=speeds->moment(p.alternate,cell);
                    float left=p.x[i],right=p.x[i+1];
                    if(lag>0){
                        auto travel=factor.previous(speed,lag,NAN);
                        // Match the first two moments of the earlier cell.
                        // Truncate travel at zero and the start of the run.
                        float width=right-left;
                        float extra=.5f*(sqrtf(width*width+12*travel.variance)-width);
                        left=std::max(0.f,left-travel.mean-extra);
                        right=std::max(0.f,right-std::max(0.f,travel.mean-extra));
                        speed.variance=travel.speedVariance;
                    }
                    float l=likelihood(k,left,right,speed);
                    valid&=l>0 && std::isfinite(l);
                    factor.score.phase[p.alternate][cell]=l;
                }
            }
            if(!valid)continue;
            gain[k]=factor.apply(b.trip,a.fix.utc,tick);
            applied=true;
        }
        if(applied)path.signalGain(gain,source,stamp);
        return applied;
    }
    static ridebook::pixel::XYZ site(field::V p,float h){
        return ridebook::pixel::ecef(card::RailChart::latitude(p),card::RailChart::longitude(p),h);
    }
public:
    ridebook::pixel::RangePanel panel;
    ridebook::RadioNoise reception{.28f,25,.25f};
    float geoidM=45,heightSigma=25,unknownM=300,unknownSigma=400,missingPower=.08f;
    // The track graph lacks a timed route's elevation profile. Integrate
    // a common height error and Doppler error over each candidate tangent.
    // The graph and timetable are alternative conditional distributions.
    float graphPower=1,graphRateSigma=4;
    bool graph(card::Network& net,uint32_t at,float gap,uint32_t solutionMs=UINT32_MAX,int64_t stamp=0){
        float power=graphPower*panel.noise.weight(gap,solutionMs);
        if(panel.n<2 || !(power>0))return false;
        using Chart=card::RailChart;
        constexpr float east=ridebook::pixel::Pi/(180.*100000*Chart::dx);
        constexpr float north=ridebook::pixel::Pi/(180.*100000*Chart::dy);
        ridebook::pixel::LocalCodes patch(panel);
        field::V centre{INFINITY,INFINITY};
        return net.condition(at,[&](auto point,float a,float b,float speed,const field::Component& c,float lag){
            float variance=c.vv+graphRateSigma*graphRateSigma;
            float mid=(a+b)*.5f,width=b-a;
            if(lag>0){
                ridebook::PositionFactor factor(0);
                auto travel=factor.previous({speed,variance},lag,NAN);
                mid-=travel.mean;
                width=sqrtf(width*width+12*travel.variance);
                variance=travel.speedVariance;
            }
            float dv=sqrtf(variance);
            auto sample=[&](float x){
                auto pose=point(x);
                auto d=pose.p-centre;
                // Limit the Taylor expansion to 0.0007 radians per axis.
                // Re-centre the calculation on more distant candidates.
                if(fabsf(d.x*east)>.0007f || fabsf(d.y*north)>.0007f){
                    centre=pose.p;d={};
                    patch.centre(Chart::latitude(centre),Chart::longitude(centre),unknownM);
                }
                float cost=patch.cost(d.x*east,d.y*north,32*pose.d.x*east,32*pose.d.y*north,speed,dv,unknownSigma);
                return expf(-power*cost);
            };
            float middle=sample(mid),offset=.387298335f*width;
            if(!(offset>0))return middle;
            float left=sample(mid-offset),right=sample(mid+offset);
            return (8*middle+5*(left+right))/18;
        },stamp);
    }
    bool ranges(Path& path,uint32_t at,float gap,uint32_t solutionMs=UINT32_MAX,uint32_t request=0,int64_t utcMs=0,unsigned first=0){
        if(panel.n<2)return false;
        float weight=panel.noise.weight(gap,solutionMs);
        if(!(weight>0))return false;
        card::RouteAudit::Stamp stamp{at,uint32_t(utcMs/1000),request,uint16_t(utcMs%1000)};
        return condition(path,card::RouteAudit::Ranges,stamp,[&](unsigned k,float left,float right,Moment speed){
            auto vote=[&](float chain){
                auto pose=path.trace({int(k),1,0},chain);
                float h=path.height(k,chain);bool known=std::isfinite(h);
                h=known?h+geoidM:unknownM;
                auto xy=site(pose.p,h);
                // Convert a chart direction to an ECEF tangent before projecting
                // the trajectory's velocity onto each line of sight.
                auto delta=site(pose.p+pose.d*32.f,h)-xy;
                auto unit=delta*(1/std::max(.1,delta.norm()));
                double cost=panel.cost(xy,unit*speed.mean,known?heightSigma:unknownSigma,
                                       unit*sqrtf(std::max(0.f,speed.variance)));
                return expf(-weight*float(cost));
            };
            float mid=(left+right)*.5f,x=(right-left)*.387298335f;
            float centre=vote(mid);
            return x>0?(8*centre+5*(vote(mid-x)+vote(mid+x)))/18:centre;
        },first);
    }
    bool survey(Path& path,const Sky& s,ridebook::RailRadio& rf,float railMass=1,uint32_t request=0){
        // A complete, empty report differs from an absent callback.
        if(!rf.sample(s.at,0,1,s.n,s.seen,s.good,0,s.gl,reception,railMass*path.openTrack(s.at,reception)))return false;
        auto& e=rf.latest();
        return condition(path,card::RouteAudit::PhoneSky,{s.at,0,request},[&](unsigned k,float left,float right,Moment speed){
            auto& map=path.branch(k).profile.portals();
            auto p=ridebook::PortalFactor::exposure(map,0,left,right,e.portalM+e.surveySeconds*speed.mean);
            // The phone may be in a pocket. Mix in an uninformative screen
            // channel and temper successive reports from the same carriage.
            return e.screening+(1-e.screening)*e.likelihood(p.cover,p.surface);
        });
    }
};
}
