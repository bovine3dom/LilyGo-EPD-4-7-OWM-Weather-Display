// SPDX-License-Identifier: GPL-3.0-only
// For each directional pair of legs, find the numbered station rails
// reachable through switches on both sides. A coordinate alone cannot
// join railways on different levels.
#include "context_io.hpp"
#include <map>
#include <unordered_set>

namespace {
using namespace ridebook::context;
using Reach=std::unordered_set<unsigned>;
struct Side {
    Vec end,near,far,toward;
    bool present=false;
    Side(const Tables& t,const Leg* l,bool after){
        if(!l || l->shape==None)return;
        auto arc=t.arc(l->shape);
        auto at=[&](unsigned m){
            unsigned cm=std::min(l->hi-l->lo,m*100);
            return arc.at(after?l->lo+cm:l->hi-cm);
        };
        end=at(0);near=at(60);far=at(1300);
        unsigned length=std::min(1300u,(l->hi-l->lo)/100);
        toward=(at(length>35?length-35:0)-far).unit();
        present=length>=120;
    }
};
Reach reach(const Board& g,const Side& s){
    Reach result;
    if(!s.present)return result;
    // Snap the approach, never the station name or platform centroid.
    unsigned start=None;double best=40*40;
    g.grid.near(s.far,40,[&](unsigned i){
        if(g.e[i].kind&32)return;
        auto v=g.delta(2*i);double n=v.square(),dot=v.dot(s.toward);
        if(n<.01 || dot*dot<.8*n)return;
        Vec d=s.far-g.point(2*i);
        double loss=(d-v*std::clamp(d.dot(v)/n,0.,1.)).square()+400*(1-dot*dot/n);
        if(loss<best){best=loss;start=2*i+(dot<0);}
    });
    if(start==None)return result;
    const auto gauge=g.tags[start/2].gauge;
    using Item=std::pair<double,unsigned>;
    std::priority_queue<Item,std::vector<Item>,std::greater<Item>> pending;
    pending.push({0,start});
    while(!pending.empty()){
        auto [cost,a]=pending.top();pending.pop();
        if(cost>1900 || !result.insert(a).second)continue;
        if(result.size()>4096)return {};
        auto v=g.delta(a);auto u=v.unit();
        if(a!=start)cost+=v.length();
        for(unsigned b=g.node(a^1).start;b!=None;b=g.arcs[b].next){
            if(b==(a^1) || g.tags[b/2].gauge!=gauge || result.count(b))continue;
            auto next=g.delta(b);
            if(!next.square() || !v.square() || next.unit().dot(u)>.25)pending.push({cost,b});
        }
    }
    return result;
}
struct Rail {
    unsigned arc;
    Vec p;
    double along,across;
};
struct Extension {uint8_t along=0;int8_t across=0;};
Extension extension(const Board& g,unsigned arc,Vec p,Vec u,int direction){
    Extension out;
    std::vector<Vec> samples;
    auto ref=g.tags[arc/2].ref;
    // The local tangent is common to all alternatives. Stop when one
    // linear shift would move the rail by over 1.5 m, or a switch branches.
    for(unsigned hops=0;hops<64;++hops){
        auto delta=g.point(arc^1)-p;
        double x=direction*delta.dot(u),y=delta.dot(u.normal());
        if(x< -1 || (!samples.empty() && x<=samples.back().x))break;
        if(x>1){
            if(std::abs(y)>.55*x+1)break;
            int a=std::min(220,int(x)),b=std::lround(y*a/x);
            if(std::any_of(samples.begin(),samples.end(),[&](Vec q){return std::abs(q.x*b/a-q.y)>1.5;}))break;
            out={uint8_t(a),int8_t(b)};if(a==220)break;
            samples.push_back({x,y});
        }
        unsigned next=None;
        for(unsigned j=g.node(arc^1).start;j!=None;j=g.arcs[j].next){
            if(j==(arc^1) || g.tags[j/2].ref!=ref)continue;
            if(next!=None)return out;
            next=j;
        }
        if(next==None)break;
        arc=next;
    }
    return out;
}
struct Builder {
    const Tables& t;
    const Board& g;
    Sink<uint32_t> offsets{"track-index"};
    Sink<uint8_t> data{"tracks"};
    using Key=std::array<uint32_t,6>;
    std::map<Key,unsigned> cache;
    unsigned groups=0,n=0;
    Builder(const Tables& tables,const Board& graph):t(tables),g(graph){data.put(0);}
    void word(int32_t v){for(int i=0;i<4;++i)data.put(uint32_t(v)>>(8*i));}
    unsigned section(const Leg* in,const Leg* out){
        Side left(t,in,false),right(t,out,true);
        if(!left.present && !right.present)return 0;
        if(in && out && (left.end-right.end).square()>150*150)return 0;
        Vec p=in?left.end:right.end;
        Vec u=(in?left.end-left.near:right.near-right.end).unit();
        if(!u.square())return 0;
        bool reverse=in && out && u.dot((right.near-right.end).unit())<-.8;
        std::unordered_set<unsigned> nearby;
        g.grid.near(p,150,[&](unsigned i){if(g.tags[i].ref)nearby.insert(i);});
        if(nearby.size()<2)return 0;
        auto a=reach(g,left),b=reach(g,right);
        if((left.present && a.empty()) || (right.present && b.empty()))return 0;
        std::map<unsigned short,Rail> picked;
        for(unsigned i:nearby){
            auto v=g.delta(i*2);double length=v.length();
            if(length<.1)continue;
            double dot=v.dot(u);if(std::abs(dot)<.88*length)continue;
            auto arc=2*i+unsigned(dot<0);
            if((left.present && !a.count(arc)) || (right.present && !b.count(arc^unsigned(!reverse))))continue;
            auto start=g.point(2*i);
            Vec pos=start+v*std::clamp((p-start).dot(u)/dot,0.,1.);
            double along=std::abs((pos-p).dot(u)),across=(pos-p).dot(u.normal());
            if(along>25 || std::abs(across)>140)continue;
            auto& current=picked[g.tags[i].ref];
            if(!current.p.square() || along<current.along ||
               (along==current.along && std::abs(across)<std::abs(current.across)))
                current={arc,pos,along,across};
        }
        std::vector<Rail> rails;
        for(auto& row:picked)rails.push_back(row.second);
        std::sort(rails.begin(),rails.end(),[](auto x,auto y){return x.across<y.across;});
        std::vector<Rail> keep;
        for(auto r:rails){
            if(keep.empty() || r.across-keep.back().across>2.5)keep.push_back(r);
            else if(r.along<keep.back().along)keep.back()=r;
        }
        if(keep.size()<2 || keep.size()>32)return 0;
        unsigned offset=data.count;++groups;
        data.put(keep.size());data.put(std::lround(-127*u.y));data.put(std::lround(127*u.x));
        for(auto r:keep){
            word(std::lround(r.p.x));word(std::lround(r.p.y));
            for(int dir:{-1,1}){
                auto e=extension(g,r.arc^unsigned(dir<0),r.p,u,dir);
                data.put(e.along);data.put(e.across);
            }
        }
        return offset;
    }
    void run(){
        t.each([&](Run r,const auto& legs){
            for(unsigned k=0;k<r.n;++k){
                auto in=k?&legs[k-1]:nullptr,out=k+1<r.n?&legs[k]:nullptr;
                if((in && in->shape==None) || (out && out->shape==None) || t.calls[r.first+k].flags==5){
                    offsets.put(0);continue;
                }
                Leg a=in?*in:Leg{},b=out?*out:Leg{};
                auto [it,add]=cache.try_emplace({a.shape,a.lo,a.hi,b.shape,b.lo,b.hi});
                if(add)it->second=section(in,out);
                n+=it->second!=0;offsets.put(it->second);
            }
        });
        std::cout<<"{\"contexts\":"<<cache.size()<<",\"groups\":"<<groups<<",\"calls\":"<<n
                 <<",\"track_bytes\":"<<data.count<<"}\n";
    }
};
}
int main(int argc,char** argv){
    try{
        check(argc>=2,"platforms edges.bin [additional-table-dir ...]");
        Board g(argv[1]);auto home=std::filesystem::current_path();
        for(int i=1;i<argc;++i){
            if(i>1)std::filesystem::current_path(home/argv[i]);
            Tables t;Builder(t,g).run();
        }
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
