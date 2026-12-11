// SPDX-License-Identifier: GPL-3.0-only
// Headless adapter. The meter receives station geometry and fresh fixes only.
#include "ride_meter.hpp"
#include "station_gate.hpp"
#include <fstream>
#include <iostream>
#include <vector>
int main(int argc,char** argv){
    if(argc!=2)return 2;
    std::ifstream file(argv[1]);std::vector<ridebook::Anchor> anchors;ridebook::Anchor a{};
    while(file>>a.id>>a.chain>>a.east>>a.north)anchors.push_back(a);
    if(anchors.empty() || !file.eof())return 2;
    ridebook::StationGate gate;ridebook::RideMeter m;uint32_t t=0;float kmh,s,x,y,sigma;
    while(std::cin>>t>>kmh>>s>>x>>y>>sigma)
        m.fix(t,kmh,gate.locate(anchors.data(),anchors.size(),s,x,y,sigma));
    if(!std::cin.eof())return 2;
    m.new_trip(t,[](const ridebook::RideMeter& end){
        std::cout<<"summary "<<end.elapsed_ms<<' '<<end.observed_ms<<' '<<end.moving_ms<<' '<<end.missing_ms()
                 <<' '<<end.moving_quantile(50)<<' '<<end.moving_quantile(90)<<' '<<end.moving_quantile(95)<<'\n';
        for(unsigned i=0;i<end.visit_count;++i){auto& v=end.visits[i];
            std::cout<<"stop "<<v.station<<' '<<v.first_ms<<' '<<v.last_ms<<' '<<v.arrival_seen<<' '<<v.departure_seen<<'\n';}
        return true;
    });
}
