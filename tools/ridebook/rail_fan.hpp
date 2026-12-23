// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../field_atlas/tracker.hpp"
#include "rail_density.hpp"
#include "rail_departure.hpp"
#include "rail_rolling.hpp"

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
    float speedMemory=180,paceWeight=.35f,scatter=.18f,paceScatter=.18f;
    float rangeDiffusion=1; // share of independent progress noise after a code burst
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
    static constexpr unsigned K=field::BeamSize,Steps=K>6?32768:8192,Roads=K>6?1024:256;
    struct Step {float end;int edge;}; // signed one-based edge, metres from the fix
    struct Road {
        unsigned first,n,parent,child,sibling;
        bool open; // continuation outside memory or outside the loaded graph
    } roads[Roads];
    Step steps[Steps];
    unsigned used=0,n=0,roots[2*K]{};
    struct Motion {
        float centre,spread,low,high,speed;
        const float* extra=nullptr;
        float origin=0,baseSpread=0;
        float at(int i)const{
            // A stopped path can have many identical knots. Store these
            // directly. Subtracting a large cruise prediction and adding
            // it back can reverse adjacent knots by one float step.
            if(baseSpread>0)return extra[i]+(centre-origin)+std::max(0.f,spread-baseSpread)*MotionLaw::z(i);
            return centre+spread*MotionLaw::z(i)+(extra?extra[i]:0.f);
        }
    };
    float advance[2*K][MotionLaw::Cells+1];
    field::Component anchors[2*K];
    // u is the quantile of distance on the original motion law. Within a
    // road the probability up to u is below + rate*(u-entry). Recompute
    // this scratch array on every query. Geometry alone persists.
    struct Flow {float entry,below,rate;};
    Flow flow[Roads];
    struct Lane {unsigned root,road;float weight,start;bool done;Motion motion;};
    Lane lanes[K];
    // One score per motion rank and prefix of the path at observation
    // time. A later split inherits the score on the common approach.
    // Road identifiers last until clear(). New geometry replays the raw
    // epochs. A display query only reads this grid.
    static constexpr int N=MotionLaw::Cells;
    struct Grid {
        struct Row {uint16_t prefix[N];float log[N];} rows[K];
        unsigned n=0;
        float at=0;
    } evidence{};
    unsigned prefix(unsigned road,float s)const{
        while(roads[road].parent && s<last(roads[road].parent).end)road=roads[road].parent;
        return road;
    }
    float previous(unsigned road,int cell)const{
        if(evidence.n)for(unsigned r=road;r;r=roads[r].parent)
            for(unsigned k=0;k<evidence.n;++k)
                if(evidence.rows[k].prefix[cell]==r)return evidence.rows[k].log[cell];
        // A newly available hypothesis gets the marginal likelihood.
        return 0;
    }
    // Conditional on a path, the old distance rank becomes uncertain as
    // fresh acceleration noise accumulates. A mixture of the same rank
    // and an independent prior draw matches the OU rank correlation.
    // Keep the path odds from the observations through later junctions.
    float diffusion(unsigned root,float t)const{
        float gap=t-evidence.at;
        if(!(gap>0 && noise.rangeDiffusion>0))return 0;
        auto& c=anchors[root];
        RailCovariance cov{c.xx,c.xv,c.vv};
        float sigma=std::max(1.f,noise.scatter*c.speed);
        float rho=cov.after(std::max(0.f,c.age-gap),sigma).correlation(gap,sigma);
        return std::min(1.f,noise.rangeDiffusion*(1-rho));
    }
    RollingRanks<2*K> rolling;
    void posterior(PositionDensity& d,field::Axis* origin,float t,float motionWeight=0){
        // Recreate the conditional CDF from the untouched kinematic law.
        // Scale all paths together. Keep the known missing fraction.
        float peak=-INFINITY,logs[K][N];
        for(unsigned j=0;j<d.n;++j){
            auto& p=d.paths[j];
            for(int i=0;i<N;++i){
                float w=p.law.mass(i);
                float factor=motionWeight?motionWeight*rolling.log(lanes[j].root,i):previous(lanes[j].road,i);
                float l=w>0?logf(w)+logf(p.mass)+factor:-INFINITY;
                peak=std::max(peak,l);logs[j][i]=l;
            }
        }
        if(!std::isfinite(peak))return;
        float total=0;
        for(unsigned j=0;j<d.n;++j){
            auto& p=d.paths[j];float sum=0;
            float fresh=motionWeight?0:diffusion(lanes[j].root,t);
            auto prior=p.law;
            for(int i=0;i<N;++i)p.law.cdf[i+1]=sum+=expf(logs[j][i]-peak);
            total+=sum;p.mass=sum;
            if(!sum)continue;
            for(int i=1;i<N;++i)p.law.cdf[i]=(1-fresh)*(p.law.cdf[i]/sum)+fresh*prior.at(i);
            p.law.cdf[N]=1;
            int m=0;while(m+1<N && p.law.at(m+1)<.5f)++m;
            p.chain=p.x[m]+(p.x[m+1]-p.x[m])*((.5f-p.law.at(m))/p.law.mass(m));
            p.sigma=sqrtf(p.secondMoment(p.chain));
        }
        for(unsigned j=0;j<d.n;++j){
            lanes[j].weight=d.paths[j].mass*=d.total/total;
            for(unsigned k=j;k && lanes[k].weight>lanes[k-1].weight;--k){
                std::swap(lanes[k],lanes[k-1]);std::swap(origin[k],origin[k-1]);
                std::swap(d.paths[k],d.paths[k-1]);
            }
        }
        while(d.n && !d.paths[d.n-1].mass)--d.n;
    }
    const Graph& g;
    TurnNoise noise;
    DepartureClock clock;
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
            // A connected ring has no terminal. Keep one lap, leaving
            // room for the other candidates even on an isolated loop.
            if(step==steps[a.first].edge || used==Steps){a.open=true;break;}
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
        if(end>=m.high)return 1;
        if(end<=m.low)return 0;
        if(!m.extra)return MotionLaw::percentile((end-m.centre)/m.spread);
        // Invert the projected cells, including the departure tail, at
        // every turnout and map boundary. Split only mass that arrived.
        int a=0,b=MotionLaw::Cells;
        while(b-a>1){int h=(a+b)/2;if(m.at(h)<=end)a=h;else b=h;}
        return MotionLaw::normal(a)+(MotionLaw::normal(b)-MotionLaw::normal(a))*
            (end-m.at(a))/(m.at(b)-m.at(a));
    }
    // Once both supports have passed a merge, paths on the same
    // directed edge can differ only by their incoming distances. Pool
    // sub-cell differences and retain the variance between the routes.
    bool join(Lane& l,const Lane& other){
        if(l.root!=other.root || l.done || other.done)return false;
        auto& a=roads[l.road];auto& b=roads[other.road];
        if(!a.parent || !b.parent || steps[a.first].edge!=steps[b.first].edge)return false;
        float start=last(a.parent).end,offset=start-last(b.parent).end;
        auto& m=l.motion;auto& q=other.motion;
        if(m.low<start || q.low+offset<start)return false;
        float delta=q.centre+offset-m.centre;
        if(fabsf(delta)>MotionLaw::z(MotionLaw::Half+1)*std::min(q.spread,m.spread))return false;
        l.weight+=other.weight;
        float share=other.weight/l.weight;
        m.centre+=share*delta;
        m.spread=sqrtf((1-share)*m.spread*m.spread+share*q.spread*q.spread+share*(1-share)*delta*delta);
        l.start=m.low=std::min(m.low,q.low+offset);m.high=std::max(m.high,q.high+offset);
        flow[l.road]={0,0,l.weight};
        return true;
    }
    void offer(unsigned& count,unsigned capacity,Lane l){
        if(!(l.weight>0))return;
        for(unsigned j=0;j<count;++j)if(join(l,lanes[j])){
            --count;for(;j<count;++j)lanes[j]=lanes[j+1];
            break;
        }
        unsigned j=count;
        while(j && lanes[j-1].weight<l.weight){if(j<capacity)lanes[j]=lanes[j-1];--j;}
        if(j<capacity){lanes[j]=l;if(count<capacity)++count;}
    }
    void split(Lane l,unsigned& count,unsigned capacity,RailGoal goal){
        auto& m=l.motion;auto& r=roads[l.road];auto end=last(l.road);
        int node=to(end.edge);
        // Rank reads by the mass likely to need the next window during
        // the camera lookahead. Painting and scoring only inspect RAM.
        auto incoming=flow[l.road];
        if(r.open && !g.loaded(node))frontier(node,incoming.rate*(1-retained(m,end.end-25*m.speed)));
        float u=retained(m,end.end);
        float prefix=incoming.below+incoming.rate*(u-incoming.entry);
        if(r.open || end.end>=m.high){
            if(r.open)l.weight=prefix;
            l.done=true;offer(count,capacity,l);return;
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
        float best=INFINITY;int main=0;
        choices([&](int step,float cost){if(cost<best){best=cost;main=step;}});
        if(!std::isfinite(best)){
            // A physical track end inside a fully loaded area.
            l.done=true;offer(count,capacity,l);return;
        }
        float sum=0;choices([&](int,float cost){sum+=expf(best-cost);});
        choices([&](int step,float cost){
            // Only probability that has reached the turnout takes an exit.
            // Store the common approach once, on the most likely exit.
            float rate=incoming.rate*expf(best-cost)/sum;
            float shared=step==main?prefix:0;
            float w=shared+rate*(1-u);
            // Branches below the precision of the parent mass cannot
            // change its float CDF. They still enter the normaliser.
            if(w<=l.weight*std::numeric_limits<float>::epsilon() ||
               (count==capacity && w<=lanes[count-1].weight))return;
            auto child=extend(l.road,step,end.end);
            if(child){
                flow[child]={u,shared,rate};
                offer(count,capacity,{l.root,child,w,step==main?l.start:std::max(m.low,end.end),false,m});
            }
        });
    }
public:
    DepartureNoise departure;
    EpisodeNoise episodes;
    float observedStand=0;
    RunningRestriction::Sample running(const field::Component& c,float u,float shift=0)const{
        auto draw=episodes.draw(u);
        if(draw.onset>=c.age)return {c.age,1};
        RunningRestriction clock;
        if(!draw.leg(INFINITY,std::max(c.speed,c.speed+shift),clock))return {c.age,1};
        return clock.at(c.age);
    }
    // A code observation selects a motion rank, including its speed.
    // Use this same clock for the marker after the observation.
    float rankSpeed(const field::Component& c,float u,float wait)const{
        float extra=departure.probability>0?departure.progress(c.age-wait,c.speed).mps:0;
        return extra+c.speed*(episodes.enabled()?running(c,u).rate:1);
    }
    explicit RailFan(const Graph& graph,TurnNoise model={}):g(graph),noise(model){}
    void forgetEvidence(){evidence.n=0;rolling.clear();}
    // A block observes the speed on each possible departure or interruption
    // clock. The speed at a fixed rank is the same on every exit of a fork.
    // Avoid a graph projection for every sample in a delayed packet.
    template<class Bank> bool roll(const Bank& bank,float start,const RollingTrace& trace){
        if(!trace.current(rolling.cursor))rolling.clear();
        if(!(departure.probability>0 || episodes.enabled()))return false;
        uint32_t ms=uint32_t(std::llround(double(start)*1000.));
        return trace.drain(rolling.cursor,[&](uint32_t end,uint32_t,float score){
            int32_t elapsed=end-ms;
            if(elapsed<=0)return false;
            if(uint32_t(elapsed)<RollingTrace::Step)score*=float(elapsed)/RollingTrace::Step;
            float t=start+elapsed/1000.f;
            if(departure.probability>0)clock.prepare(departure,observedStand);
            return rolling.add(t,score,[&](unsigned root,auto vote){
                field::Component c;
                if(!bank.component(t,root%K,c,{},true))return;
                if(root>=K){
                    if(!departure.probability)return;
                    c.speed=0;
                }
                for(int i=0;i<N;++i)vote(i,cellSpeed(c,i));
            });
        });
    }
    float cellSpeed(const field::Component& c,int i)const{
        float wait=departure.probability>0?.5f*(clock.wait[i]+clock.wait[i+1]):INFINITY;
        return rankSpeed(c,.5f*(MotionLaw::normal(i)+MotionLaw::normal(i+1)),wait);
    }
    void clear(){forgetEvidence();used=n=0;request=0;boundary=-1;std::fill_n(roots,2*K,0);}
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
    // Score each supported cell at the measurement epoch. The callback
    // integrates over its extent and returns a positive likelihood. Use
    // a separate work grid so a failed sample leaves the posterior intact.
    template<class Bank,class Vote> bool condition(const Bank& bank,float t,PositionDensity& scratch,Vote vote){
        if(evidence.n && t<evidence.at)return false;
        field::Axis axes[K];field::Pose pose;
        if(!project(bank,t,K,{},scratch,axes,pose,nullptr,false))return false;
        Grid next{};next.n=scratch.n;next.at=t;
        float peak=-INFINITY;
        for(unsigned j=0;j<scratch.n;++j){
            const auto& lane=lanes[j];auto& row=next.rows[j];
            auto& p=scratch.paths[j];auto& anchor=anchors[lane.root];
            auto point=[&](float x){return trace(bank,axes[j],x,nullptr);};
            for(int i=0;i<N;++i)if(p.law.mass(i)>0){
                float x=p.x[i],y=p.x[i+1];
                float speed=lane.motion.extra?cellSpeed(anchor,i):lane.motion.speed;
                float v=vote(point,x,y,speed,anchor);
                if(!(v>0 && std::isfinite(v)))return false;
                row.prefix[i]=uint16_t(prefix(lane.road,axes[j].s+.5f*(x+y)));
                row.log[i]=previous(lane.road,i)+logf(v);
                peak=std::max(peak,row.log[i]);
            }
        }
        float z=0;
        for(unsigned j=0;j<scratch.n;++j){
            auto& p=scratch.paths[j];auto& row=next.rows[j];
            for(int i=0;i<N;++i)if(row.prefix[i])z+=p.mass*p.law.mass(i)*expf(row.log[i]-peak);
        }
        if(!(z>0))return false;
        float norm=peak+logf(z/scratch.total);
        for(unsigned j=0;j<scratch.n;++j)for(float& l:next.rows[j].log)l-=norm;
        evidence=next;return true;
    }
    template<class Bank> bool project(const Bank& bank,float t,unsigned capacity,RailGoal goal,
                                     PositionDensity& law,field::Axis* origin,field::Pose& pose,float* marker=nullptr,
                                     bool conditioned=true){
        law.clear();capacity=std::min(capacity,K);unsigned count=0;float prior=0;
        bool waiting=departure.probability>0 && !goal.known && !(goal.cruise>0);
        if(waiting)clock.prepare(departure,observedStand);
        // At rest the sign of a map edge supplies no direction evidence.
        // Keep a second exit from each anchor inside the same beam budget.
        for(unsigned i=0;i<(waiting?2*K:K);++i){
            Motion m;auto& c=anchors[i];
            if(!bank.component(t,i%K,c,{},true))continue;
            float reverse=waiting?departure.reverse(c.age,c.speed):0.f;
            float w=expf(-c.cost)*(i<K?1-reverse:reverse);prior+=w;
            if(i>=K){
                if(1-reverse==1.f)continue;
                c.origin.dir=-c.origin.dir;c.speed=0;c.xv=0;
            }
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
            float paceTime=c.age-noise.speedMemory*fade;
            m.centre=window.limit(c.age*c.speed+shift*paceTime);
            RailCovariance cov{c.xx,c.xv,c.vv};
            // A common error in the cruising speed lasts for the whole
            // gap. Its integrated variance grows faster than transient
            // acceleration noise, but starts with zero position error.
            float drift=paceTime*noise.paceScatter*m.speed;
            float scatter=std::max(1.f,noise.scatter*c.speed);
            m.spread=sqrtf(cov.after(c.age,scatter).xx+drift*drift);
            if((waiting || episodes.enabled()) && c.age>0){
                // Couple a larger receiver quantile with earlier departure.
                // Integrate an in-flight interruption on the moving portion
                // only. A possible departure from rest has its own clock.
                float last=-INFINITY,cruise=c.age*c.speed+paceTime*shift;
                for(int j=0;j<=MotionLaw::Cells;++j){
                    auto extra=waiting?departure.progress(c.age-clock.wait[j],c.speed):LegSpeed::Point{};
                    advance[i][j]=extra.metres;
                    if(episodes.enabled()){
                        auto episode=running(c,MotionLaw::normal(j),shift);
                        // Ranks before brake onset share the ordinary
                        // projection. Reuse its covariance on each frame.
                        float base=cruise,spread=m.spread,v=c.speed+shift*fade;
                        if(episode.progress<c.age){
                            float t=episode.progress,f=-expm1f(-t/noise.speedMemory);
                            float elapsed=t-noise.speedMemory*f;
                            v=c.speed+shift*f;base=t*c.speed+elapsed*shift;
                            float error=elapsed*noise.paceScatter*v;
                            spread=sqrtf(cov.after(t,scatter).xx+error*error);
                        }
                        float position=base+spread*MotionLaw::z(j)+extra.metres;
                        // As for the service bank, keep the cells ordered.
                        last=std::max(last,position);
                        advance[i][j]=last;
                        if(j==MotionLaw::Half){
                            m.speed=v*episode.rate;
                            m.origin=m.centre=last;
                            m.baseSpread=m.spread;
                        }
                    }
                    if(j==MotionLaw::Half)m.speed+=extra.mps;
                }
                m.extra=advance[i];
            }
            m.low=std::max(window.low,m.at(0));
            m.high=std::min(window.high,m.at(MotionLaw::Cells));
            flow[roots[i]]={0,0,w};
            offer(count,capacity,{i,roots[i],w,m.low,false,m});
        }
        // Within each receiver hypothesis visit switches in order. This
        // lets two approaches meet before either takes another turnout.
        for(;;){
            unsigned j=0;while(j<count && lanes[j].done)++j;
            if(j==count)break;
            for(unsigned k=j+1;k<count;++k)
                if(!lanes[k].done && lanes[k].root==lanes[j].root && last(lanes[k].road).end<last(lanes[j].road).end)j=k;
            auto l=lanes[j];--count;for(;j<count;++j)lanes[j]=lanes[j+1];
            split(l,count,capacity,goal);
        }
        for(unsigned j=0;j<count;++j){
            auto& l=lanes[j];auto& m=l.motion;auto& c=anchors[l.root];
            float end=last(l.road).end,hi=std::min(m.high,end),lo=std::min(l.start,hi);
            if(lo<0)bank.trace(c.origin,lo,&lo);
            auto& a=origin[j];a={-1-int(l.road),1,m.centre};
            float x[MotionLaw::Cells+1];MotionLaw cdf;
            unsigned road=l.road;float floor=retained(m,l.start);
            for(int i=MotionLaw::Cells;i>=0;--i){
                x[i]=std::clamp(m.at(i),lo,hi)-a.s;
                float u=MotionLaw::normal(i);
                if(u<=floor)continue;
                while(roads[road].parent && u<flow[road].entry)road=roads[road].parent;
                auto f=flow[road];
                cdf.cdf[i]=std::min(1.f,(f.below+f.rate*(u-f.entry))/l.weight);
            }
            cdf.cdf[MotionLaw::Cells]=1;
            law.project({},x,cdf,l.weight,1,false,false);
        }
        law.omittedMass=prior>0?std::clamp(1-law.total/prior,0.f,1.f):1;
        law.partial=law.omittedMass>.0001f;
        if(!count)return false;
        bool radio=conditioned && evidence.n && t>=evidence.at;
        if(radio)posterior(law,origin,t);
        // The range posterior already includes its own age diffusion.
        // Condition those same cells on motion, with its separate memory.
        float motion=conditioned && !goal.known && !(goal.cruise>0)?rolling.weight(t):0;
        if(motion)posterior(law,origin,t,motion);
        count=law.n;
        // Splitting the upper tail at a future turnout must not pull the
        // median backwards. All exits from this anchor measure progress
        // on the same distance clock. Project it onto a supported point.
        auto& lead=lanes[0];auto& m=lead.motion;auto& anchor=anchors[lead.root];
        auto same=[&](unsigned j){return lanes[j].root==lead.root;};
        float weight=0;
        for(unsigned j=0;j<count;++j)if(same(j))weight+=lanes[j].weight;
        auto& p=law.paths[0];
        float centre=std::clamp(law.medianOf(same,weight),p.low,p.high);
        if(marker)*marker=centre;
        pose=trace(bank,origin[0],centre);
        pose.v=m.speed;pose.state=anchor.mean.state;
        if((radio || motion) && m.extra && (episodes.enabled() || motion) &&
           !goal.known && !(goal.cruise>0)){
            float u=retained(m,centre+m.centre);
            pose.v=rankSpeed(anchor,u,waiting?departure.wait(u,observedStand):INFINITY);
        }
        if(anchor.age>field::UnassistedSeconds || last(lead.road).end<m.centre)pose.state=field::Stale;
        return true;
    }
};
}
