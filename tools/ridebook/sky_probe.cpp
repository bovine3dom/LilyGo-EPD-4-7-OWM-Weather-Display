// SPDX-License-Identifier: GPL-3.0-only
// Replay a private stream of receiver directions or query a forecast. Shared arithmetic with the badge.
#include "sky_arc.hpp"
#include <iostream>
int main(){
    using namespace ridebook::sky;
    Sky sky{};unsigned sv,t,az,el,flags;
    float lon,lat;char op;
    std::ios::sync_with_stdio(false);std::cin.tie(nullptr);
    while(std::cin>>op){
        if(op=='R'){sky={};continue;}
        if(!(std::cin>>sv>>t>>lon>>lat))return 1;
        Site site(lon,lat);
        if(op=='+'){
            if(!(std::cin>>az>>el>>flags))return 1;
            sky.observe(sv,t,site,az,el,flags);
        }else if(op=='?'){
            Bearing b;
            if(sky.predict(sv,t,site,b))std::cout<<b.az<<' '<<b.el<<'\n';
            else std::cout<<"nan nan\n";
        }else return 1;
    }
    return std::cin.eof()?0:1;
}
