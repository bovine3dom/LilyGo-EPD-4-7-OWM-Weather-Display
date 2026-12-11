// SPDX-License-Identifier: GPL-3.0-only
// Replay sampled receiver epochs on the exact badge graph. Output contains aggregate counts and distances.
#include "../../firmware/atlas_pro/src/ride_flight.h"
#include "../../firmware/atlas_pro/src/swiss_graph.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
using badge::FlightRow;
using field::V;
namespace {
struct Counts {
    unsigned fixes=0,local=0,wider=0,gained=0,lost=0,remote=0,far=0,damaged=0,repeated=0;
    std::vector<float> distances;
    void print(){
        std::sort(distances.begin(),distances.end());
        std::cout<<"{\"sampled_fixes\":"<<fixes<<",\"damaged_records\":"<<damaged<<",\"repeated_epochs\":"<<repeated
                 <<",\"local_rail\":"<<local<<",\"wide_rail\":"<<wider<<",\"added_rail\":"<<gained<<",\"lost_rail\":"<<lost
                 <<",\"wide_uncertain\":"<<remote<<",\"nearest_over_1000m\":"<<far;
        for(int p:{50,95}){std::cout<<",\"nearest_within_1km_p"<<p<<"_m\":";
            if(distances.empty())std::cout<<"null";else std::cout<<std::lround(distances[(p*distances.size()+99)/100-1]);}
        std::cout<<"}\n";
    }
};
// Compute distance independently of the tracker gates, service selection and marker. Include full segments.
float nearest(const badge::SwissGraph& graph,V raw){
    float best=INFINITY;
    graph.nearby(raw,1000,[&](int i){auto e=graph.edge(i);auto a=graph.node(e.a),d=graph.node(e.b)-a;
        float dd=field::dot(d,d);if(dd<.01f)return;
        auto r=raw-(a+d*std::clamp(field::dot(raw-a,d)/dd,0.f,1.f));best=std::min(best,field::dot(r,r));});
    return std::sqrt(best);
}
}
int main(int argc,char** argv){
    if(argc!=3){std::cerr<<"Usage: flight-tracks swiss.bin private.ride\n";return 2;}
    std::ifstream map(argv[1],std::ios::binary),log(argv[2],std::ios::binary);badge::SwissGraph graph;
    if(!map || !log){std::cerr<<"Could not open map or capture.\n";return 2;}
    std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(map),{}};
    if(!graph.begin(bytes.data(),bytes.size())){std::cerr<<"Invalid railway map.\n";return 2;}
    field::Tracker<badge::SwissGraph> local(graph);field::Tracker<badge::SwissGraph,true> wide(graph);
    Counts c;FlightRow r;uint32_t boot=0,last=0,tod=UINT32_MAX,elapsed=0;bool live=false;
    while(log.read(reinterpret_cast<char*>(&r),sizeof(r))){
        if(r.tag!=0x31474c52 || r.crc!=ridebook::record_crc(reinterpret_cast<uint8_t*>(&r),sizeof(r)-4)){
            ++c.damaged;live=false;continue;}
        if(r.kind==5 || r.boot!=boot)live=false;
        if(r.kind!=1 || r.x==INT32_MIN || r.y==INT32_MIN)continue;
        uint32_t step=r.ms-last;
        if(live && step<=15000 && tod<86400000 && r.tod<86400000){uint32_t delta=(86400000+r.tod-tod)%86400000;
            if(!delta){++c.repeated;continue;}
            if(std::abs(int64_t(delta)-step)<=1500)step=delta;}
        if(!live || step>15000){local.reset();wide.reset();elapsed=0;}else elapsed+=step;
        live=true;boot=r.boot;last=r.ms;tod=r.tod;
        const float angle=r.course*.01745329252f,v=r.speed*.1f;V raw{float(r.x),float(r.y)},vel{};
        if(r.course>=0 && r.course<360 && r.speed>=0)vel={v*std::sin(angle),v*std::cos(angle)};
        field::Fix f{float(elapsed)/1000.f,raw,vel,float(r.sigma),r.speed>=0,v};local.update(f);wide.update(f);
        auto before=local.predict(f.t),after=wide.predict(f.t);bool a=before.edge>=0,b=after.edge>=0;
        ++c.fixes;c.local+=a;c.wider+=b;c.gained+=b && !a;c.lost+=a && !b;c.remote+=b && after.state==field::Coasting;
        float d=nearest(graph,raw);if(d<=1000)c.distances.push_back(d);else ++c.far;
    }
    if(log.gcount() || !log.eof()){std::cerr<<"Incomplete capture.\n";return 1;}
    c.print();
}
