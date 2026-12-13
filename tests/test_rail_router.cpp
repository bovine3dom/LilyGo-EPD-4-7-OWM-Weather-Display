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
    void edge(unsigned i,unsigned j,uint16_t forward=90,uint16_t back=90,uint8_t use=0,uint8_t kind=0){
        assert(i<j);Edge e{i+1,j+1,points.at(i),points.at(j),kind};Speeds s{forward,back,use};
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
    // The nearest platform is a stub. A second rail on a different
    // level reaches the next call. The same A-B pair needs both routes.
    Fixture levels({{-3000,0},{-1800,0},{0,0},{0,45},{3000,45},{0,0},{0,2500}});
    levels.edge(0,1);levels.edge(1,2);levels.edge(1,3);levels.edge(3,4);levels.edge(5,6);
    levels.open();
    auto origin=levels.at(0),via=levels.at(2),east=levels.at(4),north=levels.at(6);
    Path first,second;
    assert(levels.graph.route(origin,via,90,first)==Status::Routed && first.points.back().y==0);
    Router::Exits exits;
    assert(levels.graph.onward(via,east,90,exits)==Status::Routed);
    assert(levels.graph.route(origin,via,90,first,nullptr,{},&exits,true)==Status::Routed);
    assert(first.points.back().y==45);
    Arrival at{first.lastArc,true};
    assert(levels.graph.route(via,east,90,second,nullptr,at)==Status::Routed);
    assert(second.points.front().y==45 && levels.graph.connects(at,second.firstArc));
    // The crossing has identical coordinates but different OSM nodes.
    assert(levels.graph.onward(via,north,90,exits)==Status::Routed);
    assert(levels.graph.route(origin,via,90,path,nullptr,{},&exits,true)==Status::NoPath);
    assert(levels.graph.route(via,north,90,path,nullptr,at)==Status::Disconnected);
    // A real turnback at a passenger stop uses the same rail in reverse.
    assert(levels.graph.onward(via,origin,90,exits)==Status::Routed);
    assert(levels.graph.route(origin,via,90,path,nullptr,{},&exits,false)==Status::NoPath);
    assert(levels.graph.route(origin,via,90,path,nullptr,{},&exits,true)==Status::Routed);
    assert(levels.graph.route(via,origin,90,second,nullptr,{path.lastArc,true})==Status::Routed);
    assert((path.lastArc^1)==second.firstArc);
    assert(crossing.graph.onward(crossing.at(1),crossing.at(3),90,exits)==Status::Routed);
    assert(crossing.graph.route(crossing.at(0),crossing.at(1),90,path,nullptr,{},&exits,true)==Status::NoPath);
    // The branch reaches the platform on a short service track.
    // Only the station stop permits reversal through the facing switch.
    Fixture stub({{-2400,0},{-750,0},{0,0},{-2100,450},{-320,90},{-8,90}});
    stub.edge(0,1);stub.edge(1,2);stub.edge(1,4);stub.edge(3,4);stub.edge(4,5,30,25,0,64);
    stub.open();
    auto west=stub.at(0),platform=stub.at(2),branch=stub.at(3);
    assert(stub.graph.route(west,platform,90,path)==Status::Routed && path.points.back().y==0);
    assert(stub.graph.onward(platform,branch,90,exits)==Status::Routed);
    assert(stub.graph.route(west,platform,90,path,nullptr,{},&exits,false)==Status::NoPath);
    assert(stub.graph.route(west,platform,90,first,nullptr,{},&exits,true)==Status::Routed);
    assert(first.points.back().y==90 && first.track.back().limit==30);
    assert(stub.graph.route(platform,branch,90,second,nullptr,{first.lastArc,true})==Status::Routed);
    assert(second.track.front().limit==25 && (first.lastArc^1)==second.firstArc);
    // A siding in the middle cannot bridge two disconnected railways,
    // even if a different service track enables a retry at the origin.
    Fixture yard({{-3000,0},{-2900,0},{-300,0},{300,0},{3000,0}});
    yard.edge(0,1,25,25,0,64);yard.edge(1,2);yard.edge(2,3,25,25,0,64);yard.edge(3,4);yard.open();
    assert(yard.graph.route(yard.at(0),yard.at(4),90,path)==Status::NoPath);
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
