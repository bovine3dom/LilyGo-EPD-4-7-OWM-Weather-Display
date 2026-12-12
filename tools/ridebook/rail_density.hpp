// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_session.hpp"

namespace ridebook {
// A read-only view of the bounded bank. All distances refer to the SAME section.
// Each path has its own centre and spread. A second possible departure splits
// its service's weight between two paths. The selected path is still the marker.
struct PositionDensity {
    struct Path {
        RunKey key;
        float chain,sigma,mass;
        bool platform,alternate;
    };
    Path paths[2*CoastKeys::Limit];
    unsigned n=0;
    float total=0;
    bool partial=false;
    void add(RunKey key,float chain,float sigma,float weight,bool platform,bool alternate=false){
        if(!(weight>0) || !std::isfinite(chain) || !std::isfinite(sigma) || n>=2*CoastKeys::Limit)return;
        unsigned i=n++;
        while(i && paths[i-1].mass<weight){paths[i]=paths[i-1];--i;}
        paths[i]={key,chain,std::max(1.f,sigma),weight,platform,alternate};
        total+=weight;
    }
    // Gaussian approximation to each path's timing and measurement spread.
    // Divide by sigma: equal mass in a narrow interval has a higher peak.
    float density(float s)const{
        float sum=0;
        for(unsigned j=0;j<n;++j){
            auto& p=paths[j];float z=(s-p.chain)/p.sigma;
            if(fabsf(z)<4)sum+=p.mass/p.sigma*expf(-.5f*z*z);
        }
        return total?sum*(.39894228f/total):0;
    }
    float peak()const{
        float top=0;
        for(unsigned i=0;i<n;++i)top=std::max(top,density(paths[i].chain));
        return top;
    }
};
}
