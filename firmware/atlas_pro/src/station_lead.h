// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "field_trips.h"
#include "ride_fix.h"

namespace badge {
// The timetable measures a service from its first call. A carriage can
// stand several hundred metres behind the first vertex of the route.
// Follow connected railway edges back into the station for that part of
// the position axis. Keep the clock and the packed route coordinates.
class StationLead {
    static constexpr int Max=48;
    struct Point {field::V xy;float distance;};
    Point path[Max];
    int line=-1,dir=0,n=0;
    float first=0;
    template<class Graph> void build(const Graph& graph,field::Pose origin){
        auto p=origin.p,back=origin.d*(-1);
        path[0]={p,0};n=1;
        int node=-1;float match=.9f;
        // At a crossing, use the vertex of the outgoing service edge.
        graph.nearby(p,2,[&](int i){
            auto e=graph.edge(i);
            for(int k:{e.a,e.b})if(field::norm(graph.node(k)-p)<1){
                auto d=graph.node(k==e.a?e.b:e.a)-p;
                float length=field::norm(d);
                if(length>0 && field::dot(d,origin.d)>match*length){
                    match=field::dot(d,origin.d)/length;node=k;
                }
            }
        });
        while(node>=0 && n<Max && path[n-1].distance<600){
            int next=-1;float best=.65f;
            graph.incident(node,[&](int i){
                auto e=graph.edge(i);int k=e.a==node?e.b:e.a;
                auto delta=graph.node(k)-p;float length=field::norm(delta);
                if(length>0){
                    float score=field::dot(delta,back)/length;
                    if(score>best){best=score;next=k;}
                }
            });
            if(next<0)break;
            node=next;auto q=graph.node(node);float d=field::norm(q-p);
            path[n]={q,path[n-1].distance+d};++n;
            back=(q-p)*(1/d);p=q;
        }
    }
public:
    // Only the range behind the first call uses the extra graph edges.
    // The marker and every ribbon sample call this same projector.
    field::Pose pose(const FieldTrips& lines,int which,float chain,int heading,float v,field::State state)const{
        float d=(first-chain)*dir;
        if(which!=line || n<2 || d<=0)return lines.pose(which,chain,heading,v,state);
        int i=1;while(i+1<n && path[i].distance<d)++i;
        auto a=path[i-1],b=path[i];
        auto u=(b.xy-a.xy)*(1/(b.distance-a.distance));
        return {a.xy+u*(std::min(d,b.distance)-a.distance),u*float(-dir*heading),v,-1,state};
    }
    template<class Graph>
    void observe(const Graph& graph,const FieldTrips& lines,int which,const ridebook::RunPlan& q,
                 const RideReading& r,Location on,ridebook::TunnelAnchor& anchor){
        if(!r.utc || !q.active(r.utc) || q.n<2 || !(r.sigma>=0 && std::isfinite(r.sigma)))return;
        int forward=q.direction();float s=q.stop(0).chain;
        if(on.s>=0 && (on.s-s)*forward>1)return;
        auto origin=lines.pose(which,s,forward,0,field::Tracked);
        auto delta=r.raw-origin.p;
        if(field::dot(delta,origin.d)>=0 || field::dot(delta,delta)>600*600)return;
        if(line!=which || dir!=forward || first!=s){
            line=which;first=s;dir=forward;n=0;
            if(graph.ready() && (dir>0?first:lines.length(which)-first)<1)build(graph,origin);
        }
        float length=dir>0?s:lines.length(which)-s;
        float best=on.s>=0?on.lateral2:400*400,lead=0;
        bool moving=r.kmh>7.2f && field::dot(r.course,r.course)>.8f;
        if(n>=2){
            length=path[n-1].distance;
            for(int i=1;i<n;++i){
                auto a=path[i-1],b=path[i];
                auto u=(b.xy-a.xy)*(1/(b.distance-a.distance));
                if(moving && field::dot(u,r.course)>-.55f)continue;
                auto rel=r.raw-a.xy;
                float t=std::clamp(field::dot(rel,u),0.f,b.distance-a.distance);
                auto err=rel-u*t;float d2=field::dot(err,err);
                if(d2<best){best=d2;lead=a.distance+t;}
            }
        }else if(length>1){
            auto hit=lines.on(which,r.raw,r.course,r.kmh/3.6f,0,400).loc;
            if(hit.s>=0 && (!moving || hit.dir==dir) && hit.lateral2<best){
                best=hit.lateral2;lead=(s-hit.s)*dir;
            }
        }
        if(!(lead>0 && lead<=600 && best<400*400))return;
        // Only the cross-track residual contributes to location noise.
        // Keep the receiver's position separate from the timetable datum.
        float sigma=hypotf(r.sigma,sqrtf(best)),speed=r.kmh/3.6f;
        bool hold=anchor.at==r.tick && anchor.station==q.stop(0).id;
        anchor={{r.utc,s,dir,0,sigma,speed},r.tick,hold?anchor.station:0u,
                hold?anchor.observed:0u,speed,sigma};
        if(!hold && moving && r.filter.xx>0 && r.velocity>=0 && r.loc.dir==dir){
            lead=std::clamp(lead-dir*r.shift,0.f,length);
            anchor.sigma=sqrtf(r.filter.xx+best);anchor.mps=r.velocity;
            anchor.cross=r.filter.xv;anchor.speedVar=r.filter.vv;
        }
        anchor.lead=lead;anchor.extent=length;
    }
};
}
