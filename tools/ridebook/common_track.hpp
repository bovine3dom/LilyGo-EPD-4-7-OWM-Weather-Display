// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace ridebook {
// Two trains can give the same physical path at a measurement and
// different forecasts further along it. Share only the timing part of
// this measurement. Keep the motion update on each train at full strength.
struct CommonTrack {
    float fraction=0,probeM=120,widthM=35;
    struct Section {
        float x0=NAN,y0=NAN,x1=NAN,y1=NAN; // ordered points either side of the fix
        float prior=0,geometry=0,joint=NAN,position=NAN; // log weights and likelihoods
    };
    float affinity(const Section& a,const Section& b)const{
        auto sq=[](float v){return v*v;};
        float d2=sq(a.x0-b.x0)+sq(a.y0-b.y0)+sq(a.x1-b.x1)+sq(a.y1-b.y1);
        return widthM>0 && std::isfinite(d2)?expf(-.25f*d2/(widthM*widthM)):0;
    }
    static float add(float x,float y){
        if(x==-INFINITY)return y;
        if(y==-INFINITY)return x;
        return std::max(x,y)+log1pf(expf(-fabsf(x-y)));
    }
    template<size_t N> void pool(std::array<Section,N>& a,unsigned n)const{
        if(!(fraction>0 && fraction<1) || n<2 || n>N)return;
        // q is the prior times the lateral likelihood. The symmetric
        // denominator gives q_i P_ij = q_j P_ji. Each row moves at most
        // 'fraction' of its mass, even at a junction with partial overlap.
        std::array<float,N> q,degree,joint,position;
        for(unsigned i=0;i<n;++i){
            auto& s=a[i];joint[i]=s.joint;position[i]=s.position;
            q[i]=degree[i]=s.prior+s.geometry;
        }
        auto link=[&](unsigned i,unsigned j){
            if(!std::isfinite(joint[i]) || !std::isfinite(joint[j]))return 0.f;
            return affinity(a[i],a[j]);
        };
        for(unsigned i=0;i<n;++i)for(unsigned j=0;j<i;++j)if(float k=link(i,j)){
            float w=logf(k);
            degree[i]=add(degree[i],q[j]+w);degree[j]=add(degree[j],q[i]+w);
        }
        for(unsigned i=0;i<n;++i){
            float moved=0,total=-INFINITY,spatial=-INFINITY;
            for(unsigned j=0;j<n;++j)if(i!=j)if(float k=link(i,j)){
                float logP=logf(fraction)+logf(k)+(q[j]-std::max(degree[i],degree[j]));
                moved+=expf(logP);
                float offset=logP+(a[i].geometry-a[j].geometry);
                total=add(total,offset+joint[j]);
                if(std::isfinite(position[i]))spatial=add(spatial,offset+position[j]);
            }
            if(total==-INFINITY)continue;
            float own=log1pf(-std::min(moved,fraction));
            a[i].joint=add(own+joint[i],total);
            if(std::isfinite(position[i]))a[i].position=add(own+position[i],spatial);
        }
    }
};
}
