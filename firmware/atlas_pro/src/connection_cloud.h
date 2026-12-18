// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/rail_kinematics.hpp"

namespace badge {
// The two station marginals use the same zero-centred motion law. Merge
// adjacent cells in pairs, preserving mass, symmetry and second moment.
// This gives 12 x 12 nodes inside the 192-point recorder budget.
template<class Emit> bool connectionCloud(float sigma,Emit emit){
    using Law=ridebook::MotionLaw;
    static_assert(Law::Cells==24);
    if(!(sigma>0 && std::isfinite(sigma)))return false;
    float p[12],x[12];
    for(int i=0;i<6;++i){
        int left=Law::Half+2*i;
        float square=0,weight=0;
        for(int j=left;j<left+2;++j){
            float w=Law::normal(j+1)-Law::normal(j),a=Law::z(j),b=Law::z(j+1);
            weight+=w;square+=w*(a*a+a*b+b*b)/3;
        }
        p[i]=p[11-i]=weight;
        x[i]=sigma*sqrtf(square/weight);x[11-i]=-x[i];
    }
    for(int i=0;i<12;++i)for(int j=0;j<12;++j)if(!emit(x[i],x[j],p[i]*p[j]))return false;
    return true;
}
}
