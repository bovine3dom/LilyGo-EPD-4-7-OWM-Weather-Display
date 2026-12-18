// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../field_atlas/tracker.hpp"
#include "rail_density.hpp"

namespace ridebook {
// Ground metres in the local graph. A dated train can have an uncertain
// alignment and still supply a weak running-speed and destination prior.
struct RailGoal {
    field::V next{};
    float cruise=0;
    bool known=false;
};
struct TurnNoise {
    float turn=100,slow=12,minor=2,crossover=1.5f,goal=.75f;
    float speedMemory=180,paceWeight=.35f,scatter=.18f;
    // A von Mises direction likelihood. Sharp turns and crossovers
    // become less plausible with speed. Adjacent lines can share a stop.
    float cost(float speed,float cosine,unsigned flags,float progress)const{
        float fast=speed*speed/(speed*speed+slow*slow);
        return (1-cosine)*(4+turn*fast)+fast*((flags&2?minor:0)+(flags&4?crossover:0))-goal*progress;
    }
};

// A road is the chain of edges between two switches. Paths share all
// roads before a split. The index of the last road identifies the entire
// path, including the way it entered a trailing switch. Cache geometry
// only: each query starts with the original receiver weights and time.
template<class Graph> class RailFan {
    static constexpr unsigned K=field::BeamSize,Steps=8192,Roads=256;
    struct Step {float end;int edge;}; // signed one-based edge, metres from the fix
    struct Road {
        unsigned first,n,parent,child,sibling;
        bool open; // continuation outside memory or outside the loaded graph
    } roads[Roads];
    Step steps[Steps];
    unsigned used=0,n=0,roots[K]{};
    struct Motion {
        float centre,spread,low,high,speed;
        field::Component anchor;
    } motion[K];
    struct Lane {unsigned root,road;float weight,kept;bool done;};
    Lane lanes[K];
    const Graph& g;
    TurnNoise noise;
    static int id(int step){return std::abs(step)-1;}
    int from(int step)const{auto e=g.edge(id(step));return step>0?e.a:e.b;}
    int to(int step)const{auto e=g.edge(id(step));return step>0?e.b:e.a;}
    field::V unit(int step)const{
        auto v=g.node(to(step))-g.node(from(step));return v*(1/field::norm(v));
    }
    const Step& last(unsigned r)const{auto& a=roads[r];return steps[a.first+a.n-1];}
    // Zero denotes a missing road. Use one-based handles in the tree.
    unsigned extend(unsigned parent,int step,float start){
        if(parent)for(unsigned j=roads[parent].child;j;j=roads[j].sibling)
            if(steps[roads[j].first].edge==step)return j;
        if(n+1==Roads || used==Steps)return 0;
        unsigned r=++n;auto& a=roads[r];
        a={used,0,parent,0,parent?roads[parent].child:0,false};
        if(parent)roads[parent].child=r;
        do {
            int node=to(step);
            start+=field::norm(g.node(node)-g.node(from(step)));
            steps[used++]={start,step};++a.n;
            if(!g.loaded(node)){a.open=true;break;}
            unsigned choices=0;int next=0;
            g.incident(node,[&](int i){if(i!=id(step)){next=i;++choices;}});
            if(choices!=1)break;
            step=(g.edge(next).a==node?1:-1)*(next+1);
            // A closed loop can exhaust the same budget as a long line.
            if(used==Steps){a.open=true;break;}
        }while(true);
        return r;
    }
    float request=0;
    int boundary=-1;
    void frontier(int node,float weight){
        if(weight>request){request=weight;boundary=node;}
    }
    // Return the mass up to a storage cut. A cut has no station atom.
    static float retained(const Motion& m,float end){
        return end>=m.high?1.f:end<=m.low?0.f:MotionLaw::percentile((end-m.centre)/m.spread);
    }
    static void offer(Lane* v,unsigned& count,unsigned capacity,Lane l){
        if(!(l.weight>0))return;
        unsigned j=count;
        while(j && v[j-1].weight<l.weight){if(j<capacity)v[j]=v[j-1];--j;}
        if(j<capacity){v[j]=l;if(count<capacity)++count;}
    }
    void split(Lane l,unsigned& count,unsigned capacity,RailGoal goal){
        auto& m=motion[l.root];auto& r=roads[l.road];auto end=last(l.road);
        int node=to(end.edge);
        if(r.open && !g.loaded(node) && end.end<m.high+25*m.speed)frontier(node,l.weight);
        if(r.open || end.end>=m.high){
            l.kept=retained(m,end.end);l.weight*=l.kept;l.done=true;
            offer(lanes,count,capacity,l);return;
        }
        auto ahead=unit(end.edge),target=goal.next-g.node(node);
        target=goal.known?target*(1/std::max(1.f,field::norm(target))):field::V{};
        auto choices=[&](auto visit){
            g.incident(node,[&](int i){
                if(i==id(end.edge))return;
                auto e=g.edge(i);int k=(e.a==node?1:-1)*(i+1);auto d=unit(k);
                visit(k,noise.cost(m.speed,field::dot(ahead,d),e.flags,field::dot(target,d)));
            });
        };
        float best=INFINITY;
        choices([&](int,float cost){best=std::min(cost,best);});
        if(!std::isfinite(best)){
            // A physical track end inside a fully loaded area.
            l.done=true;offer(lanes,count,capacity,l);return;
        }
        float sum=0;choices([&](int,float cost){sum+=expf(best-cost);});
        choices([&](int step,float cost){
            float w=l.weight*expf(best-cost)/sum;
            // Branches below the precision of the parent mass cannot
            // change its float CDF. They still enter the normaliser.
            if(w<=l.weight*std::numeric_limits<float>::epsilon() ||
               (count==capacity && w<=lanes[count-1].weight))return;
            auto child=extend(l.road,step,end.end);
            if(child)offer(lanes,count,capacity,{l.root,child,w,1,false});
        });
    }
public:
    explicit RailFan(const Graph& graph,TurnNoise model={}):g(graph),noise(model){}
    void clear(){used=n=0;request=0;boundary=-1;std::fill_n(roots,K,0);}
    int pending()const{return boundary;}
    static bool routed(field::Axis a){return a.id< -1;}
    // Walk the recorded prefix when projecting points behind the median.
    // Only the small negative tail before the original fix uses the
    // receiver's backwards trace on the original edge.
    template<class Bank> field::Pose trace(const Bank& bank,field::Axis a,float offset,float* reached=nullptr)const{
        unsigned r=unsigned(-1-a.id);float s=a.s+offset;
        if(!r || r>n)return {{},{},0,-1,field::Free};
        while(roads[r].parent && s<last(roads[r].parent).end)r=roads[r].parent;
        auto& road=roads[r];unsigned lo=road.first,hi=lo+road.n-1;
        s=std::min(s,steps[hi].end);
        while(lo<hi){unsigned mid=(lo+hi)/2;if(steps[mid].end<s)lo=mid+1;else hi=mid;}
        auto q=steps[lo];auto d=unit(q.edge);auto p=g.node(to(q.edge));
        if(s<0){
            float len=field::norm(p-g.node(from(q.edge)));
            float back=s;
            auto pose=bank.trace({id(q.edge),q.edge>0?1:-1,q.edge>0?len-q.end:q.end},s,&back);
            if(reached)*reached=back-a.s;
            return pose;
        }
        if(reached)*reached=s-a.s;
        return {p+d*(s-q.end),d,0,id(q.edge),field::Coasting};
    }
    template<class Bank> bool project(const Bank& bank,float t,unsigned capacity,RailGoal goal,
                                     PositionDensity& law,field::Axis* origin,field::Pose& pose){
        law.clear();capacity=std::min(capacity,K);unsigned count=0;float prior=0;
        for(unsigned i=0;i<K;++i){
            auto& m=motion[i];auto& c=m.anchor;
            if(!bank.component(t,i,c,{},true))continue;
            float w=expf(-c.cost);prior+=w;
            auto a=c.origin;int step=a.dir*(a.id+1);
            if(!roots[i]){
                float len=field::norm(g.node(to(step))-g.node(from(step)));
                roots[i]=extend(0,step,a.dir>0?-a.s:a.s-len);
            }
            if(!roots[i])continue;
            auto window=RailWindow::reachable(0,1,c.age,c.speed,sqrtf(c.xx),sqrtf(c.vv));
            if(!c.speed)window.low=-window.high;
            float shift=goal.cruise>0 && c.speed>0?noise.paceWeight*(goal.cruise-c.speed):0;
            float fade=-expm1f(-c.age/noise.speedMemory);
            // Integrate the same exponential transition for distance and
            // speed. An old display-speed threshold never caps distance.
            m.speed=c.speed+shift*fade;
            m.centre=window.limit(c.age*c.speed+shift*(c.age-noise.speedMemory*fade));
            RailCovariance cov{c.xx,c.xv,c.vv};
            m.spread=sqrtf(cov.after(c.age,std::max(1.f,noise.scatter*c.speed)).xx);
            m.low=std::max(window.low,m.centre+MotionLaw::z(0)*m.spread);
            m.high=std::min(window.high,m.centre+MotionLaw::z(MotionLaw::Cells)*m.spread);
            offer(lanes,count,capacity,{i,roots[i],w,1,false});
        }
        // Expand the most probable unfinished path. Children share the
        // incoming mass. Keep the beam bounded even in a station throat.
        for(;;){
            unsigned j=0;while(j<count && lanes[j].done)++j;
            if(j==count)break;
            auto l=lanes[j];--count;for(;j<count;++j)lanes[j]=lanes[j+1];
            split(l,count,capacity,goal);
        }
        for(unsigned j=0;j<count;++j){
            auto& l=lanes[j];auto& m=motion[l.root];auto& c=m.anchor;
            float end=last(l.road).end,hi=std::min(m.high,end),lo=std::min(m.low,hi);
            if(lo<0)bank.trace(c.origin,lo,&lo);
            auto& a=origin[j];a={-1-int(l.road),1,std::min(m.centre,hi)};
            float x[MotionLaw::Cells+1];MotionLaw cdf;
            for(int i=0;i<=MotionLaw::Cells;++i){
                x[i]=std::clamp(m.centre+m.spread*MotionLaw::z(i),lo,hi)-a.s;
                cdf.cdf[i]=std::min(1.f,MotionLaw::normal(i)/l.kept);
            }
            law.project({},x,cdf,l.weight,1,false,false);
            if(!j){
                pose=trace(bank,a,law.paths[0].chain);
                pose.state=c.mean.state;pose.v=m.speed;
                if(c.age>field::UnassistedSeconds || end<m.centre)pose.state=field::Stale;
            }
        }
        law.omittedMass=prior>0?std::clamp(1-law.total/prior,0.f,1.f):1;
        law.partial=law.omittedMass>.0001f;
        return count!=0;
    }
};
}
