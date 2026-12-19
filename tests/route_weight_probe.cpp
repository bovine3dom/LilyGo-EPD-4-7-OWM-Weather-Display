// SPDX-License-Identifier: GPL-3.0-only
// Compile with -c for the microcontroller size check. The host probe also
// checks the little-endian wire representation against the Python fitter.
#include "../tools/ridebook/route_weight.hpp"
using Gate=ridebook::RouteWeight;
extern "C" float routeCorrection(const Gate::Features& f,const Gate::Stump* trees,unsigned size){
    return Gate::correction(f,trees,size);
}
#ifdef ROUTE_WEIGHT_HOST
#include <cassert>
#include <cstdio>
int main(int argc,char** argv){
    assert(argc==2);
    auto file=fopen(argv[1],"rb");assert(file);
    Gate::Stump trees[Gate::Limit];auto n=fread(trees,sizeof(trees[0]),Gate::Limit,file);
    assert(n && fgetc(file)==EOF);fclose(file);
    Gate::Features f{};
    while(scanf("%hd",&f.x[0])==1){
        for(int i=1;i<Gate::Fields;++i)assert(scanf("%hd",&f.x[i])==1);
        auto correction=routeCorrection(f,trees,n);
        assert(Gate::mass(0,correction)==0 && Gate::mass(1,correction)==1);
        assert(Gate::mass(.2f,correction)>0 && Gate::mass(.2f,correction)<1);
        printf("%.12g %.12g\n",correction,Gate::mass(.2f,correction));
    }
    assert(routeCorrection(f,trees,Gate::Limit+1)==0 && routeCorrection(f,nullptr,n)==0);
    trees[0].field=Gate::Fields;
    assert(routeCorrection(f,trees,n)==0);
}
#endif
