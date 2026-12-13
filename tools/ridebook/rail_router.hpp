// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Host only. Keep the two directions of each original OSM node pair adjacent.
// The arriving edge, rather than the junction alone, determines legal onward turns.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <numeric>
#include <queue>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ridebook::bake {
constexpr uint32_t None=UINT32_MAX;
struct Point {int32_t x,y;}; // WGS84 E5, longitude first
inline float longitudeScale(int32_t lat){return 1.1132f*std::cos(lat*1.745329252e-7f);}
inline float metres(Point a,Point b,float xm){
    float x=(b.x-a.x)*xm,y=(b.y-a.y)*1.1132f;return std::sqrt(x*x+y*y);
}
inline float distance(Point a,Point b){return metres(a,b,longitudeScale((a.y+b.y)/2));}
#pragma pack(push,1)
struct Edge {uint64_t a,b;Point u,v;uint8_t kind;};
struct Speeds {uint16_t forward,backward;uint8_t use;};
#pragma pack(pop)
static_assert(sizeof(Edge)==33 && sizeof(Speeds)==5);
struct Snap {uint32_t vertex;float error;};
struct Site {
    std::vector<Point> platforms;
    std::vector<Snap> snaps,station;
    Point centre{};
};
struct Arrival {
    uint32_t arc=None;
    bool stop=false;
};
struct Path {
    uint32_t firstArc=None,lastArc=None;
    struct Track {uint16_t limit;uint8_t cover;};
    std::vector<Point> points;
    std::vector<Track> track;
    float length=0,tunnel=0,fast=0,firstError=0,lastError=0;
    float freeSeconds=0;
};
// Local cells cover the primary corridor on both sides. A second running track,
// platform throat or opposite tunnel bore should receive the same penalty.
class Corridor {
    Point origin;
    float xm;
    int width,height;
    std::vector<uint8_t> occupied;
    int x(Point p)const{return int(std::floor((p.x-origin.x)*xm/400))+2;}
    int y(Point p)const{return int(std::floor((p.y-origin.y)*1.1132f/400))+2;}
public:
    explicit Corridor(const Path& path){
        Point hi=origin=path.points.front();
        for(auto p:path.points){
            origin.x=std::min(origin.x,p.x);origin.y=std::min(origin.y,p.y);
            hi.x=std::max(hi.x,p.x);hi.y=std::max(hi.y,p.y);
        }
        xm=longitudeScale((hi.y+origin.y)/2);
        width=x(hi)+3;height=y(hi)+3;
        occupied.resize(size_t(width)*height);
        auto prev=path.points.front();
        for(auto p:path.points){
            int n=1+int(metres(prev,p,xm)/200);
            for(int j=1;j<=n;++j){
                Point v{int32_t(prev.x+int64_t(p.x-prev.x)*j/n),int32_t(prev.y+int64_t(p.y-prev.y)*j/n)};
                int at=y(v)*width+x(v);
                for(int r=-1;r<=1;++r)std::fill_n(&occupied[at+r*width-1],3,1);
            }
            prev=p;
        }
    }
    bool near(Point p)const{
        int u=x(p),v=y(p);
        return u>=0 && v>=0 && u<width && v<height && occupied[v*width+u];
    }
    bool distinct(const Path& other)const{
        float total=0,longest=0,stretch=0;
        for(unsigned j=1;j<other.points.size();++j){
            Point p=other.points[j],q=other.points[j-1];
            if(near(p) || near(q)){stretch=0;continue;}
            auto d=metres(q,p,xm);total+=d;stretch+=d;longest=std::max(longest,stretch);
        }
        return longest>=3000 && total>=other.length*.03f;
    }
};
enum class Status { Routed, NoSnap, Disconnected, NoPath, Detour, Budget, Count };
class Router {
    static constexpr unsigned Siding=64;
    struct Node {Point p;uint32_t first=None;uint8_t rails=0;};
    struct Arc {uint32_t to,next;float metres;uint16_t speed;uint8_t kind,use;};
    struct Visit {float cost=INFINITY;uint32_t prev=None;};
    struct Step {
        float total,cost;uint32_t arc;
        bool operator<(const Step& o)const{return total==o.total?arc>o.arc:total>o.total;}
    };
    std::vector<Node> nodes;
    std::vector<Arc> arcs;
    std::vector<uint32_t> group,visited;
    std::vector<float> goal;
    std::vector<Visit> best;
    static constexpr int Cell=1200;
    std::vector<std::pair<uint32_t,uint32_t>> cells;
    static uint32_t cell(int x,int y){return uint32_t(y)*32000+x;}
    static int col(int x){return (x+18000000)/Cell;}
    static int row(int y){return (y+9000000)/Cell;}
    uint32_t root(uint32_t i){
        while(i!=group[i]){group[i]=group[group[i]];i=group[i];}
        return i;
    }
    static bool turns(Point a,Point b,Point c,float xm){
        float x=(b.x-a.x)*xm,y=(b.y-a.y)*1.1132f,u=(c.x-b.x)*xm,v=(c.y-b.y)*1.1132f;
        float dot=x*u+y*v;
        // A passenger train cannot turn through a trailing switch or a diamond crossing.
        return dot>=0 && dot*dot>=.12f*(x*x+y*y)*(u*u+v*v);
    }
    static unsigned speed(const Arc& a){
        return a.speed?a.speed:a.kind&Siding?25:a.use==3?250:(a.kind&7)?65:a.use==2?140:a.use==1?85:105;
    }
    static float cost(const Arc& a,unsigned pace){
        unsigned type=a.kind&7,limit=speed(a);
        // Compare distance among lines that can carry the service. Penalise a speed
        // shortfall and reserve high speed lines for services likely to need them.
        float factor=std::max(1.f,float(pace)/limit);
        if(a.use==3 && pace && pace<=130)factor*=1.6f;
        if(a.use==4)factor*=4;
        if(a.kind&Siding)factor*=2;
        if(type>=2)factor*=1.4f;
        return a.metres*factor+((a.kind&32)?25.f:0.f);
    }
public:
    static constexpr int Radius=450;
    void load(std::istream& edges,std::istream& speeds,size_t expected){
        if(!expected || expected>100000000)throw std::runtime_error("rail edge count");
        nodes.reserve(expected+expected/8);arcs.reserve(2*expected);
        {
            std::unordered_map<uint64_t,uint32_t> ids;ids.reserve(expected);
            auto add=[&](uint64_t id,Point p){
                auto [it,inserted]=ids.emplace(id,uint32_t(nodes.size()));
                if(inserted)nodes.push_back({p});
                else if(nodes[it->second].p.x!=p.x || nodes[it->second].p.y!=p.y)
                    throw std::runtime_error("changing OSM node coordinate");
                return it->second;
            };
            for(size_t i=0;i<expected;++i){
                Edge e;Speeds s;
                if(!edges.read(reinterpret_cast<char*>(&e),sizeof(e)) || !speeds.read(reinterpret_cast<char*>(&s),sizeof(s))
                   || e.a>=e.b || (e.kind&7)>4 || s.use>4 || s.forward>450 || s.backward>450)
                    throw std::runtime_error("invalid rail edge or speed");
                auto a=add(e.a,e.u),b=add(e.b,e.v);
                unsigned rail=(e.kind&Siding)?2:1;
                nodes[a].rails|=rail;nodes[b].rails|=rail;
                auto len=std::max(.1f,distance(e.u,e.v));
                arcs.push_back({b,nodes[a].first,len,s.forward,e.kind,s.use});nodes[a].first=arcs.size()-1;
                arcs.push_back({a,nodes[b].first,len,s.backward,e.kind,s.use});nodes[b].first=arcs.size()-1;
            }
            if(edges.peek()!=EOF || speeds.peek()!=EOF)throw std::runtime_error("extra rail edges");
        }
        group.resize(nodes.size());std::iota(group.begin(),group.end(),0);
        for(unsigned i=0;i<arcs.size();i+=2)group[root(arcs[i].to)]=root(arcs[i+1].to);
        cells.reserve(nodes.size());
        for(uint32_t i=0;i<nodes.size();++i){
            group[i]=root(i);auto p=nodes[i].p;cells.emplace_back(cell(col(p.x),row(p.y)),i);
        }
        std::sort(cells.begin(),cells.end());
        best.resize(arcs.size());goal.resize(nodes.size(),INFINITY);
    }
    void prepare(Site& site)const{
        if(site.platforms.empty())return;
        int64_t x=0,y=0;
        for(auto p:site.platforms){x+=p.x;y+=p.y;}
        auto n=int(site.platforms.size());site.centre={int32_t(x/n),int32_t(y/n)};
        std::vector<Snap> seen;
        for(auto p:site.platforms){
            float xm=longitudeScale(p.y);int dx=int(Radius/xm)+1;
            for(int j=row(p.y-405);j<=row(p.y+405);++j){
                auto start=cell(col(p.x-dx),j),end=cell(col(p.x+dx),j);
                auto at=std::lower_bound(cells.begin(),cells.end(),std::make_pair(start,0u));
                for(;at!=cells.end() && at->first<=end;++at){
                    auto v=at->second;auto d=metres(p,nodes[v].p,xm);
                    if(d<=Radius)seen.push_back({v,d});
                }
            }
        }
        std::sort(seen.begin(),seen.end(),[](auto a,auto b){return a.error==b.error?a.vertex<b.vertex:a.error<b.error;});
        // A service track can sit closer to the stop coordinate than the
        // main platform. Preserve the ordinary candidate set and cost.
        auto add=[](std::vector<Snap>& into,Snap p){
            if(into.size()<128 && (into.empty() || p.error<=into.front().error+120) &&
               std::none_of(into.begin(),into.end(),[&](auto s){return s.vertex==p.vertex;}))into.push_back(p);
        };
        bool siding=false;
        for(auto p:seen){
            auto rails=nodes[p.vertex].rails;
            if(rails&1)add(site.snaps,p);
            if(rails&2)siding=true;
        }
        if(siding){
            site.station=site.snaps;
            for(auto p:seen)if(nodes[p.vertex].rails&2)add(site.station,p);
        }
    }
    // The incoming arc fixes both the level and the direction at a call.
    // Reversing means retracing that very arc, even at a diamond crossing.
    bool connects(Arrival from,uint32_t out)const{
        if(from.arc==None)return true;
        if(out==None || arcs[from.arc].to!=arcs[out^1].to)return false;
        if(out==(from.arc^1))return from.stop;
        auto at=nodes[arcs[from.arc].to].p;
        return (arcs[from.arc].kind&7)==(arcs[out].kind&7) &&
            turns(nodes[arcs[from.arc^1].to].p,at,nodes[arcs[out].to].p,longitudeScale(at.y));
    }
    // Search backwards from C once for every arrival at B. The forward
    // search A -> B uses these costs only at B. Keep the two speed classes,
    // station radii and detour budgets independent.
    struct Exit {uint32_t arc;float cost;};
    using Exits=std::vector<Exit>;
    Status onward(const Site& b,const Site& c,unsigned pace,Exits& exits){
        exits.clear();Path unused;
        auto status=search(c,b,pace,unused,nullptr,{},nullptr,false,&exits);
        if(retry(c,b,status)){
            exits.clear();
            status=search(c,b,pace,unused,nullptr,{},nullptr,false,&exits,None,true);
        }
        return status;
    }
    Status route(const Site& a,const Site& b,unsigned pace,Path& path,const Corridor* avoid=nullptr,
                 Arrival from={},const Exits* exits=nullptr,bool stop=false,uint32_t finish=None){
        auto status=search(a,b,pace,path,avoid,from,exits,stop,nullptr,finish);
        if(retry(a,b,status))
            status=search(a,b,pace,path,avoid,from,exits,stop,nullptr,finish,true);
        return status;
    }
private:
    static bool retry(const Site& a,const Site& b,Status status){
        return (status==Status::NoSnap || status==Status::Disconnected || status==Status::NoPath) &&
               (!a.station.empty() || !b.station.empty());
    }
    Status search(const Site& a,const Site& b,unsigned pace,Path& path,const Corridor* avoid,
                  Arrival from,const Exits* exits,bool stop,Exits* reverse,uint32_t finish=None,bool rescue=false){
        path={};
        auto& startSet=rescue && !a.station.empty()?a.station:a.snaps;
        auto& endSet=rescue && !b.station.empty()?b.station:b.snaps;
        if(startSet.empty() || endSet.empty())return Status::NoSnap;
        for(auto i:visited)best[i]={};
        visited.clear();
        bool connected=false;
        for(auto start:startSet)if(from.arc==None || start.vertex==arcs[from.arc].to)
            for(auto end:endSet)if(group[start.vertex]==group[end.vertex])connected=true;
        if(!connected)return Status::Disconnected;
        float direct=distance(a.centre,b.centre),xm=longitudeScale(b.centre.y);
        float maxLength=3.5f*direct+2000;
        float limit=std::min(maxLength*2.5f+5000,3500000.f);
        std::priority_queue<Step> q;
        auto offer=[&](uint32_t edge,uint32_t prev,float g){
            auto& arc=arcs[edge];
            if(arc.kind&Siding){
                if(!rescue)return;
                // Keep the entire connector inside a single endpoint's
                // platform radius. Never cut through an intermediate yard.
                auto u=nodes[arc.to].p,v=nodes[arcs[edge^1].to].p;
                auto near=[&](const Site& site){
                    for(auto p:site.platforms)
                        if(distance(u,p)<=Radius && distance(v,p)<=Radius)return true;
                    return false;
                };
                if(!near(a) && !near(b))return;
            }
            g+=cost(arcs[edge^unsigned(reverse!=nullptr)],pace);
            if(avoid && avoid->near(nodes[arc.to].p))g+=arc.metres*.4f;
            if(g>=best[edge].cost || g>=limit)return;
            float total=g+.9f*metres(nodes[arc.to].p,b.centre,xm);
            if(total>=limit)return;
            if(best[edge].prev==None && !std::isfinite(best[edge].cost))visited.push_back(edge);
            best[edge]={g,prev};q.push({total,g,edge});
        };
        for(auto p:startSet)
            for(auto i=nodes[p.vertex].first;i!=None;i=arcs[i].next)
                if(connects(from,i))offer(i,None,p.error*6);
        for(auto p:endSet)goal[p.vertex]=p.error*6;
        uint32_t last=None;
        constexpr unsigned Budget=650000;
        while(!q.empty() && visited.size()<Budget){
            auto s=q.top();q.pop();
            if(s.total>=limit)break;
            if(s.cost>best[s.arc].cost)continue;
            auto at=arcs[s.arc].to;
            if((finish==None || finish==s.arc) && s.cost+goal[at]<limit){
                if(reverse){
                    // Store the *forward* arc out of B. A different level at
                    // the very same coordinates can have a different cost.
                    reverse->push_back({s.arc^1,s.cost});
                    limit=std::min(limit,s.cost+goal[at]+5000.f);
                }else{
                    float extra=0;
                    if(exits){
                        extra=INFINITY;
                        for(auto e:*exits)if(connects({s.arc,stop},e.arc))extra=std::min(extra,e.cost);
                    }
                    float total=s.cost+goal[at]+extra;
                    if(total<limit){last=s.arc;limit=total;}
                }
            }
            auto p=nodes[at].p,prev=nodes[arcs[s.arc^1].to].p;
            for(auto i=nodes[at].first;i!=None;i=arcs[i].next){
                auto& edge=arcs[i];
                if(i==(s.arc^1) || (edge.kind&7)!=(arcs[s.arc].kind&7) ||
                   !turns(prev,p,nodes[edge.to].p,longitudeScale(p.y)))continue;
                offer(i,s.arc,s.cost);
            }
        }
        if(last!=None)path.lastError=goal[arcs[last].to]/6;
        for(auto p:endSet)goal[p.vertex]=INFINITY;
        if(visited.size()>=Budget)return Status::Budget;
        if(reverse){
            if(reverse->empty())return Status::NoPath;
            // Only the difference between exits belongs in the first
            // leg's search budget. A long second leg has its own budget.
            float base=INFINITY;
            for(auto e:*reverse)base=std::min(base,e.cost);
            for(auto& e:*reverse)e.cost-=base;
            return Status::Routed;
        }
        if(last==None)return Status::NoPath;
        path.lastArc=last;
        for(auto i=last;i!=None;i=best[i].prev){
            auto& e=arcs[i];path.points.push_back(nodes[e.to].p);path.length+=e.metres;
            path.freeSeconds+=e.metres*3.6f/speed(e);
            path.track.push_back({e.speed,uint8_t(e.kind&8?2:1)});
            if(e.kind&8)path.tunnel+=e.metres;
            if(e.use==3 || e.speed>=200)path.fast+=e.metres;
            if(best[i].prev==None){
                path.firstArc=i;
                path.points.push_back(nodes[arcs[i^1].to].p);
                path.firstError=(best[i].cost-cost(e,pace)-(avoid && avoid->near(nodes[e.to].p)?e.metres*.4f:0))/6;
            }
        }
        std::reverse(path.points.begin(),path.points.end());
        std::reverse(path.track.begin(),path.track.end());
        return path.length>maxLength || path.length<30?Status::Detour:Status::Routed;
    }
};
}
