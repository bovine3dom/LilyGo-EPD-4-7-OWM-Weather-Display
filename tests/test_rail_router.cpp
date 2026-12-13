// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/rail_router.hpp"
#include <cassert>
#include <sstream>
using namespace ridebook::bake;

struct Fixture {
    std::stringstream edges,speeds;
    std::vector<Point> points;
    Router graph;
    unsigned n=0;
    explicit Fixture(std::vector<Point> xy):points(std::move(xy)){}
    void edge(unsigned i,unsigned j,uint16_t forward=90,uint16_t back=90,uint8_t use=0){
        assert(i<j);Edge e{i+1,j+1,points.at(i),points.at(j),0};Speeds s{forward,back,use};
        edges.write(reinterpret_cast<const char*>(&e),sizeof(e));
        speeds.write(reinterpret_cast<const char*>(&s),sizeof(s));++n;
    }
    Site at(unsigned i){
        Site site;site.platforms.push_back(points.at(i));graph.prepare(site);return site;
    }
    void open(){graph.load(edges,speeds,n);}
};
int main(){
    Path path;
    // The railway above a bridge has its own node. Coordinates alone give no connection.
    Fixture bridge({{-2000,0},{0,0},{2000,0},{0,-2000},{0,0},{0,2000}});
    bridge.edge(0,1);bridge.edge(1,2);bridge.edge(3,4);bridge.edge(4,5);bridge.open();
    assert(bridge.graph.route(bridge.at(0),bridge.at(5),90,path)==Status::Disconnected);
    // A diamond crossing can share a node. Trains can only continue along their line.
    Fixture crossing({{-2000,0},{0,0},{2000,0},{0,2000}});
    crossing.edge(0,1);crossing.edge(1,2);crossing.edge(1,3);crossing.open();
    assert(crossing.graph.route(crossing.at(0),crossing.at(3),90,path)==Status::NoPath);
    assert(crossing.graph.route(crossing.at(0),crossing.at(2),90,path)==Status::Routed);
    // Both branches fit a slow train. The longer branch carries fast trains in one direction.
    Fixture split({{0,0},{1500,0},{1500,600},{3000,0}});
    split.edge(0,1);split.edge(1,3);split.edge(0,2,260,50,3);split.edge(2,3,260,50,3);split.open();
    auto a=split.at(0),b=split.at(3);
    assert(split.graph.route(a,b,90,path)==Status::Routed && path.points.at(1).y==0);
    assert(split.graph.route(a,b,220,path)==Status::Routed && path.points.at(1).y==600);
    assert(path.track.size()==2 && path.track[0].limit==260 && path.track[1].cover==1);
    assert(split.graph.route(b,a,220,path)==Status::Routed && path.points.at(1).y==0);
    assert(path.track[0].limit==90);
    assert(split.graph.route({},a,220,path)==Status::NoSnap);
    // Opposite bores on the same railway stay one hypothesis. The inland line
    // separates for several kilometres and can satisfy the same running time.
    Fixture main({{0,0},{20000,0},{20000,25},{20000,5000},{30000,0},{30000,25},{30000,5000},{50000,0}});
    for(int i=1;i<=3;++i){main.edge(0,i,110,110);main.edge(i,i+3,110,110);main.edge(i+3,7,110,110);}
    main.open();
    auto start=main.at(0),finish=main.at(7);
    assert(main.graph.route(start,finish,90,path)==Status::Routed && path.length>50000);
    Corridor mask(path);Path parallel=path;
    parallel.points[1].y=25;assert(!mask.distinct(parallel));
    Path alternate;
    assert(main.graph.route(start,finish,90,alternate,&mask)==Status::Routed);
    assert(alternate.points[1].y==5000 && mask.distinct(alternate));
    assert(alternate.length>path.length && alternate.freeSeconds>path.freeSeconds);
}
