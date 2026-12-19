// SPDX-License-Identifier: GPL-3.0-only
// Read a batch of frozen distributions through a private pipe. Use the same
// observation model and pairwise distances as the live badge scorer.
#include "energy_score.hpp"
#include <cstdio>

int main(){
    unsigned n;
    float x,y,sigma;
    while(std::scanf("%u",&n)==1){
        constexpr unsigned capacity=512; // Includes every service and the expanded area grid.
        if(!n || n>capacity || std::scanf("%f%f%f",&x,&y,&sigma)!=3)return 1;
        ridebook::EnergyCloud<capacity> cloud;
        for(unsigned j=0;j<n;++j){
            float east,north,mass;
            if(std::scanf("%f%f%f",&east,&north,&mass)!=3 || !cloud.add(east,north,mass))return 1;
        }
        auto s=cloud.score(x,y,sigma);
        if(!s.valid())return 1;
        std::printf("%.9g %.9g %.9g %.9g\n",s.observed,s.raw,s.spread,s.predictiveSpread);
    }
    return std::feof(stdin)?0:1;
}
