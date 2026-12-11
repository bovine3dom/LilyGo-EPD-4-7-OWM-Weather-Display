// SPDX-License-Identifier: GPL-3.0-only
// Native host adapter. PlatformIO scans this repository from its root.
#ifndef ARDUINO
#include "tracker.hpp"
#include "ink.hpp"
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <zlib.h>

namespace {
using namespace field;
using Bytes=std::vector<uint8_t>;
void require(bool ok,const char* why) { if(!ok) throw std::runtime_error(why); }
// FATL uses little-endian records. The adapter runs on little-endian hosts.
template<class T> T get(const Bytes& b,size_t at) {
    require(at<=b.size() && sizeof(T)<=b.size()-at,"short atlas record");
    T v;std::memcpy(&v,b.data()+at,sizeof(T));return v;
}
struct Graph {
    std::vector<V> nodes;std::vector<Edge> edges;std::vector<int> offsets,adj,refs;
    std::unordered_map<uint32_t,std::pair<int,int>> bins;std::vector<bool> planned;
    double lon,lat,mx,my;
    static uint32_t key(int x,int y){return (uint32_t(uint16_t(x))<<16)|uint16_t(y);}
    explicit Graph(const char* path,bool itinerary) {
        std::ifstream in(path,std::ios::binary|std::ios::ate);auto sz=in.tellg();
        require(sz>=8 && sz<64*1024*1024,"atlas size or path");Bytes file(size_t(sz),0);
        in.seekg(0);in.read(reinterpret_cast<char*>(file.data()),sz);
        require(bool(in) && !std::memcmp(file.data(),"FATL",4) && get<uint16_t>(file,4)==1,"atlas version");
        unsigned n=get<uint16_t>(file,6); size_t end=8+16*n;
        std::unordered_map<std::string,Bytes> sections;
        for(unsigned i=0;i<n;++i) {
            size_t k=8+16*i; auto off=get<uint32_t>(file,k+4),len=get<uint32_t>(file,k+8);
            require(off==end && off<=file.size() && len<=file.size()-off,"section bounds");
            require(crc32(0,file.data()+off,len)==get<uint32_t>(file,k+12),"section checksum");
            std::string tag(reinterpret_cast<char*>(file.data()+k),4);end+=len;
            require(sections.emplace(tag,Bytes(file.begin()+off,file.begin()+end)).second,"duplicate section");
        }
        require(end==file.size(),"atlas length");
        const auto& p=sections.at("PROJ");lon=get<double>(p,0);lat=get<double>(p,8);mx=get<double>(p,16);my=get<double>(p,24);
        auto& v=sections.at("VERT");auto& e=sections.at("EDGE");
        for(size_t i=0;i<v.size();i+=8)nodes.push_back({float(get<int32_t>(v,i)),float(get<int32_t>(v,i+4))});
        offsets.assign(nodes.size()+1,0);
        for(size_t i=0;i<e.size();i+=9) {
            auto a=get<uint32_t>(e,i),b=get<uint32_t>(e,i+4);
            require(a<nodes.size() && b<nodes.size() && norm(nodes[a]-nodes[b])>0,"invalid edge");
            edges.push_back({int(a),int(b),get<uint8_t>(e,i+8)});++offsets[a+1];++offsets[b+1];
        }
        for(size_t i=1;i<offsets.size();++i) offsets[i]+=offsets[i-1];
        auto next=offsets;adj.resize(2*edges.size());
        for(size_t i=0;i<edges.size();++i){adj[next[edges[i].a]++]=int(i);adj[next[edges[i].b]++]=int(i);}
        planned.assign(edges.size(),false);
        if(itinerary){auto& ride=sections.at("RIDE");
            for(size_t i=4;i<ride.size();i+=4){auto a=get<uint32_t>(ride,i-4),b=get<uint32_t>(ride,i);
                require(a<nodes.size() && b<nodes.size(),"route vertex");
                for(int j=offsets[a];j<offsets[a+1];++j){auto e=edges[adj[j]];
                    if(unsigned(e.a)==b || unsigned(e.b)==b)planned[adj[j]]=true;}}}
        auto& r=sections.at("EIDS");for(size_t i=0;i<r.size();i+=4){auto id=get<uint32_t>(r,i);require(id<edges.size(),"invalid bin edge");refs.push_back(int(id));}
        auto& grid=sections.at("BINS");for(size_t i=0;i<grid.size();i+=12){
            auto start=get<uint32_t>(grid,i+4),count=get<uint32_t>(grid,i+8);
            require(start<=refs.size() && count<=refs.size()-start,"invalid bin range");
            bins[key(get<int16_t>(grid,i),get<int16_t>(grid,i+2))]={int(start),int(count)};
        }
    }
    bool onRoute(int id) const{return planned[id];}
    V node(int i) const{return nodes[i];} Edge edge(int i) const{return edges[i];}
    template<class F> void incident(int n,F f) const{for(int j=offsets[n];j<offsets[n+1];++j) f(adj[j]);}
    template<class F> void nearby(V p,float r,F f) const{
        for(int x=int(std::floor((p.x-r)/512));x<=int(std::floor((p.x+r)/512));++x)
            for(int y=int(std::floor((p.y-r)/512));y<=int(std::floor((p.y+r)/512));++y){
                auto i=bins.find(key(x,y));if(i==bins.end())continue;
                auto [j,n]=i->second;while(n--) f(refs[j++]);
            }
    }
};
void replay(const char* path,const char* trace,int hz,bool itinerary) {
    require(hz>=1 && hz<=60,"tick frequency 1..60");
    Graph g(path,itinerary);Tracker<Graph> tracker(g);Camera camera;std::ifstream in(trace);std::string line;
    require(bool(std::getline(in,line)),"missing GNSS CSV");
    if(!line.empty() && line.back()=='\r') line.pop_back();
    require(line=="t,lon,lat,speed,course,sigma","GNSS CSV header");
    std::vector<Fix> fixes;
    while(std::getline(in,line)) {
        std::replace(line.begin(),line.end(),',',' ');std::istringstream row(line);
        double lon,lat;float t,v,d,h;require(bool(row>>t>>lon>>lat>>v>>d>>h),"GNSS CSV row");
        require(t>=0 && t<=86400 && (fixes.empty() || t>fixes.back().t) && std::abs(lon)<=180 && std::abs(lat)<=90 && v>=0 && v<200 && h>0 && std::isfinite(d),"GNSS range/time");
        float a=d*(3.14159265f/180);fixes.push_back({t,{float((lon-g.lon)*g.mx),float((lat-g.lat)*g.my)},{v*std::sin(a),v*std::cos(a)},h});
    }
    require(!fixes.empty(),"empty GNSS trace");
    std::cout<<"t,x,y,speed,heading,state,edge,cx,cy,mpp,pan,fix,nearest,visits\n"<<std::fixed<<std::setprecision(3);
    size_t i=0;for(int tick=int(std::ceil(fixes.front().t*hz));tick<=int(std::ceil(fixes.back().t*hz));++tick){
        float t=float(tick)/hz;bool fresh=false;
        while(i<fixes.size() && fixes[i].t<=t){tracker.update(fixes[i++]);fresh=true;}
        Pose p=tracker.predict(t);bool pan=camera.update(t,p);
        int heading=p.v>.8f && p.state!=Free?headingFor({p.d.x,-p.d.y}):-1;
        std::cout<<t<<','<<p.p.x<<','<<p.p.y<<','<<p.v<<','<<heading<<','<<p.state<<','<<p.edge<<','<<camera.centre.x<<','<<camera.centre.y<<','<<camera.scale<<','<<pan<<','<<fresh<<','<<tracker.nearest<<','<<tracker.visits<<'\n';
    }
}
void paint(const char* path) {
    std::array<uint8_t,Plane> base,canvas;std::ifstream in(path,std::ios::binary);
    require(bool(in.read(reinterpret_cast<char*>(base.data()),Plane)),"expected a packed 960x540 base");
    Marker marker(base.data(),canvas.data());int x,y,h,s;
    while(std::cin>>x>>y>>h>>s){require(std::abs(long(x))<10000 && std::abs(long(y))<10000,"marker coordinate");
        marker.move(x,y,h,s!=0);std::cout.write(reinterpret_cast<char*>(canvas.data()),Plane);}
}
}
int main(int argc,char** argv){
    try {if(argc==3 && std::string(argv[1])=="ink")paint(argv[2]);
        else if((argc==5 || (argc==6 && std::string(argv[5])=="--itinerary")) && std::string(argv[1])=="replay")replay(argv[2],argv[3],std::stoi(argv[4]),argc==6);
        else throw std::runtime_error("usage: atlas replay PACK GNSS.csv HZ [--itinerary] | atlas ink BASE.raw");
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
#endif
