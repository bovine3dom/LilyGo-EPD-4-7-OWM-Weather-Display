// SPDX-License-Identifier: GPL-3.0-only
// Invert the station-pair index for rides that start between calls.
// Emit each run time once per directed geometry, even on a very long leg.
#include "context_io.hpp"
#include <map>
#include <tuple>

namespace {
using namespace ridebook::context;
constexpr int Step=4000,Margin=400; // E5. Pad a cell by at least 100 m up to 76 N.
struct Post {uint32_t start,end,run;uint16_t seq,mask;};
struct Local {int16_t x,y;uint32_t cm;};
struct ArcRef {uint32_t point,count,start,n,cm;};
struct Group {Leg leg;std::vector<Post> events;};
using Cell=std::pair<int,int>;
struct Fragment {uint32_t group,start,end;};
struct Index {
    const Tables& t;
    std::map<std::tuple<unsigned,unsigned,unsigned>,unsigned> ids;
    std::vector<Group> groups;
    std::map<Cell,std::vector<Fragment>> cells;
    Sink<Post> posts{"passes"};
    Sink<Local> points{"local"};
    Sink<ArcRef> paths{"pieces"};
    Sink<Range> grid{"grid"};
    explicit Index(const Tables& tables):t(tables){}
    void add(Leg leg,Post p){
        auto [it,created]=ids.try_emplace({leg.shape,leg.lo,leg.hi},groups.size());
        if(created)groups.push_back({leg,{}});
        groups[it->second].events.push_back(p);
    }
    void times(){
        unsigned r=0;
        t.each([&](Run run,const auto& legs){
            unsigned passenger=None;
            for(unsigned k=0;k<legs.size();++k){
                auto a=t.calls[run.first+k],b=t.calls[run.first+k+1];auto l=legs[k];
                if(a.flags<16 && a.flags!=5)passenger=k;
                if(l.shape==None || b.arr<=a.dep){passenger=None;continue;}
                if(passenger==None || k-passenger>=46)continue;
                Post p{a.dep,b.arr,r,uint16_t(passenger),run.mask};
                add(l,p);
                if(l.alternative!=None)add({l.alternative,0,t.shapes[l.alternative].length},p);
            }
            ++r;
        });
    }
    // Clip the source curve at the exact call marks. Split exceptionally
    // long chords to bound the encoded offset from a cell corner.
    struct Point {int x,y;unsigned cm;};
    void line(Leg leg,std::vector<Point>& result)const{
        auto a=t.arc(leg.shape);
        result.clear();
        auto add=[&](unsigned at){
            auto b=std::lower_bound(a.v+1,a.v+a.n-1,at,[](const Vertex& v,unsigned s){return v.cm<s;});
            auto x=b[-1];double f=double(at-x.cm)/(b->cm-x.cm);
            int i=std::lround((x.x+f*(b->x-x.x))*.1),j=std::lround((x.y+f*(b->y-x.y))*.1);
            if(!result.empty()){
                auto last=result.back();
                int n=std::max(std::abs(i-last.x),std::abs(j-last.y))/Step+1;
                for(int m=1;m<n;++m){
                    unsigned cm=last.cm+uint64_t(at-leg.lo-last.cm)*m/n;
                    if(cm>result.back().cm && cm<at-leg.lo)
                        result.push_back({last.x+int((i-last.x)*double(m)/n),last.y+int((j-last.y)*double(m)/n),cm});
                }
            }
            result.push_back({i,j,at-leg.lo});
        };
        add(leg.lo);
        auto p=std::upper_bound(a.v,a.v+a.n,leg.lo,[](unsigned s,const Vertex& v){return s<v.cm;});
        for(;p<a.v+a.n && p->cm<leg.hi;++p)add(p->cm);
        add(leg.hi);
    }
    static int bin(int x){return x<0?-1-((-x-1)/Step):x/Step;}
    void build(){
        std::vector<Point> samples;
        unsigned i=0;
        std::vector<unsigned> first;
        for(auto& g:groups){
            first.push_back(posts.count);
            std::sort(g.events.begin(),g.events.end(),[](auto a,auto b){
                return std::tie(a.start,a.end,a.run,a.seq)<std::tie(b.start,b.end,b.run,b.seq);
            });
            for(auto p:g.events)posts.put(p);
            line(g.leg,samples);
            for(unsigned j=1;j<samples.size();++j){
                auto a=samples[j-1],b=samples[j];
                for(int y=bin(std::min(a.y,b.y)-Margin);y<=bin(std::max(a.y,b.y)+Margin);++y)
                    for(int x=bin(std::min(a.x,b.x)-Margin);x<=bin(std::max(a.x,b.x)+Margin);++x){
                        auto& row=cells[{x,y}];
                        if(!row.empty() && row.back().group==i && row.back().end==j-1)row.back().end=j;
                        else row.push_back({i,j-1,j});
                    }
            }
            ++i;
        }
        check(!cells.empty(),"empty motion index");
        int x0=INT32_MAX,y0=INT32_MAX,x1=INT32_MIN,y1=INT32_MIN;
        for(auto& row:cells){
            auto [x,y]=row.first;x0=std::min(x,x0);x1=std::max(x,x1);y0=std::min(y,y0);y1=std::max(y,y1);
        }
        // Keep only the points referenced by a cell together on disk.
        // Precompute each polyline once to avoid a new interpolation per cell.
        std::vector<std::vector<Point>> geometry(groups.size());
        for(unsigned j=0;j<groups.size();++j)line(groups[j].leg,geometry[j]);
        unsigned maxPieces=0;
        for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x){
            auto it=cells.find({x,y});uint32_t start=paths.count;
            if(it!=cells.end())for(auto f:it->second){
                auto& g=groups[f.group];unsigned count=g.events.size();
                paths.put({points.count,f.end-f.start+1,first[f.group],count,g.leg.hi-g.leg.lo});
                auto& v=geometry[f.group];
                for(unsigned j=f.start;j<=f.end;++j){
                    auto p=v.at(j);int u=p.x-x*Step,w=p.y-y*Step;
                    check(std::abs(u)<=32767 && std::abs(w)<=32767,"local point extent");
                    points.put({int16_t(u),int16_t(w),p.cm});
                }
            }
            maxPieces=std::max(maxPieces,paths.count-start);
            grid.put({start,paths.count-start});
        }
        std::cout<<"{\"bounds\":["<<x0<<","<<y0<<","<<x1<<","<<y1<<"],\"step\":"<<Step
                 <<",\"groups\":"<<groups.size()<<",\"blocks\":"<<cells.size()<<",\"grid\":"<<grid.count
                 <<",\"max_pieces\":"<<maxPieces<<",\"pieces\":"<<paths.count<<",\"local\":"<<points.count
                 <<",\"passes\":"<<posts.count<<"}\n";
    }
};
}
int main(){
    try{Tables t;Index index(t);index.times();index.build();}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
