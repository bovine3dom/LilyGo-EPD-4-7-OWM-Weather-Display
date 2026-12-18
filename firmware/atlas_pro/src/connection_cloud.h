// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/rail_kinematics.hpp"

namespace badge {
// The two station marginals use the same zero-centred motion law. Merge
// adjacent cells in pairs, preserving mass, symmetry and second moment.
// The recorder can merge more cells to leave room for train branches.
template<int Side=12,bool Packed=false,class Emit> bool connectionCloud(float sigma,Emit emit){
    using Law=ridebook::MotionLaw;
    static_assert(Law::Cells==24);
    if(!(sigma>0 && std::isfinite(sigma)))return false;
    static_assert(Side>0 && Side%2==0 && Law::Cells%Side==0);
    constexpr int stride=Law::Cells/Side;
    float p[Side],x[Side];
    for(int i=0;i<Side/2;++i){
        int left=Law::Half+stride*i;
        float square=0,weight=0;
        for(int j=left;j<left+stride;++j){
            float w=Law::normal(j+1)-Law::normal(j),a=Law::z(j),b=Law::z(j+1);
            weight+=w;square+=w*(a*a+a*b+b*b)/3;
        }
        p[i]=p[Side-1-i]=weight;
        x[i]=sigma*sqrtf(square/weight);x[Side-1-i]=-x[i];
    }
    for(int i=0;i<Side;++i){
        // The SD record stores the two marginal coordinates and one
        // marginal weight. Their outer product recovers the full grid.
        if constexpr(Packed){if(!emit(x[i],x[i],p[i]))return false;}
        else for(int j=0;j<Side;++j)if(!emit(x[i],x[j],p[i]*p[j]))return false;
    }
    return true;
}
}
