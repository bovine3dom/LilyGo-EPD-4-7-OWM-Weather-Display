// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include "motion_horizon.hpp"
#include "motion_quality.hpp"
#include "estimator_budget.hpp"

namespace field {
struct V { float x=0, y=0; };
inline V operator+(V a,V b) { return {a.x+b.x,a.y+b.y}; }
inline V operator-(V a,V b) { return {a.x-b.x,a.y-b.y}; }
inline V operator*(V a,float k) { return {a.x*k,a.y*k}; }
inline float dot(V a,V b) { return a.x*b.x+a.y*b.y; }
inline float norm(V a) { return std::sqrt(dot(a,a)); }
struct Edge { int a,b; uint8_t flags; };
// speedMeasured is false for position-only epochs. speedOnly carries receiver speed without a course.
struct Fix { float t; V p,velocity; float sigma; bool speedMeasured=true; float speedOnly=-1; MotionQuality uncertainty{}; };
enum State { Tracked, Fork, Stale, Free, Coasting };
struct Pose { V p,d; float v; int edge; State state; };

// A conditional Kalman component, in metres along its own directed edge.
// The axis is anchored at the propagated mean. Costs are relative negative log weights.
struct Axis {int id=-1,dir=1;float s=0;};
// Scratch for a sequence of projections on one fixed axis. The first
// projection records the exact edge parameters from advance(). At either
// endpoint, trace the graph again to resolve direction and forks.
struct TraceSpan {
    double walked=0,room=0,initial=0;
    int dir=0,sign=0;
    V a{},u{};Pose pose{};
    bool position(float offset,V& p)const{
        if(sign!=(offset<0?-1:1))return false;
        double delta=fabsf(offset)-walked;
        if(delta<=0 || delta>=room)return false;
        p=a+u*float(initial+dir*delta);return true;
    }
};
struct Component {
    Axis origin;Pose mean;float age,speed,cost,xx,xv,vv,travel;
};
struct TravelLimit {float epoch=-1,metres=INFINITY,speed=INFINITY;};
constexpr int BeamSize=rail_limits::graph;

// Local graph proposal before a dated service is available. The filter
// competes with a fresh start on every fix. Let continuity fade across
// gaps, including the boundary of the receiver's three-second cadence.
struct TrackNoise {
    float gapSeconds=5,resetCost=14,lockedCost=24;
    float tail=1.6f,headingCost=3,headingSpeed=2,restSeconds=6;
    float acceleration=2,doppler=1,initialMps=2;
    MotionCalibration motion{};
    float survival(float seconds)const{
        float x=seconds/gapSeconds;return expf(-x*x*x*x);
    }
    float bearing(float speed)const{
        return headingCost*speed*speed/(speed*speed+headingSpeed*headingSpeed);
    }
};

// G supplies node(id), edge(id), onRoute(id), nearby(position,radius,callback), incident(node,callback).
// Work on each real fix is independent of the display rate. Costs are negative log scores.
// With an explicit area alternative these are conditional rail
// probabilities. Search the resident geometry even on a first poor fix.
// Standalone trackers also have to decide whether to report a rail lock.
template<class G, bool WideNetwork=false, bool Conditional=false> class Tracker {
    static_assert(!Conditional || WideNetwork);
    const G& g;bool railMode;TrackNoise noise;
    struct Hyp { int id=-1, dir=1; float s=0,v=0,cost=0, p00=64,p01=0,p11=4; bool verified=false,remote=false;
        uint8_t fixes=1; float travel=0; };
    // Add all predecessors of one directed edge, including the reset
    // proposal. Moment matching retains variance between those histories.
    static void combine(Hyp& a,const Hyp& b){
        if(!std::isfinite(b.cost))return;
        if(!std::isfinite(a.cost)){a=b;return;}
        float ratio=expf(-fabsf(a.cost-b.cost));
        float w=(a.cost<b.cost?ratio:1)/(1+ratio);
        float ds=b.s-a.s,dv=b.v-a.v;
        if(b.cost<a.cost){a.verified=b.verified;a.fixes=b.fixes;a.travel=b.travel;}
        a.cost=std::min(a.cost,b.cost)-log1pf(ratio);
        a.s+=w*ds;a.v+=w*dv;
        a.p00=(1-w)*a.p00+w*b.p00+w*(1-w)*ds*ds;
        a.p01=(1-w)*a.p01+w*b.p01+w*(1-w)*ds*dv;
        a.p11=(1-w)*a.p11+w*b.p11+w*(1-w)*dv*dv;
    }
    static constexpr int K=BeamSize, Limit=BeamSize>6?256:64;
    std::array<Hyp,K> old{};
    int count=0,misses=0;
    Fix last{};float lastReceived=-1,lastTrain=-1;
    std::array<Hyp,K> retained{};int retainedCount=0;float retainedAt=-1;
    bool started=false,standing=false;V standFix{};
    // A GGA can arrive before speed and course for the same epoch. Keep one pre-epoch
    // state so a late RMC can replace that update, including its branch choice and covariance.
    struct Before {
        std::array<Hyp,K> old;Fix last;V standFix;float received,train,epoch=-1;
        int count,misses;bool started,standing;
    } before{};
    // Display-only traversal cache. Distance is always relative to the last accepted observation.
    // Updating or querying this cursor never supplies an observation to the Kalman filter.
    struct Cursor {float epoch=-1;int id=-1,dir=1;double s=0,walked=0;bool fork=false,provisional=false;};
    mutable Cursor cursor;
    struct Sample { int id=-1,dir=1; float s=0,len=0,score=0; bool wide=false,remote=false; };
    // Bounded Dijkstra from the last projected position to nearby candidate endpoints.
    struct Reach {
        struct Visit { int n; float d; bool done; };
        std::array<Visit,Limit> a{}; int size=0;
        void add(int n,float d) {
            for(int i=0;i<size;++i) if(a[i].n==n) { a[i].d=std::min(d,a[i].d); return; }
            if(size<Limit) a[size++]={n,d,false};
        }
        float dist(int n) const {
            for(int i=0;i<size;++i) if(a[i].n==n) return a[i].d;
            return std::numeric_limits<float>::infinity();
        }
    };
    float length(Edge e) const { return norm(g.node(e.b)-g.node(e.a)); }
    V point(int id,float s) const { auto e=g.edge(id);auto a=g.node(e.a),d=g.node(e.b)-a;return a+d*(s/norm(d)); }
    Reach explore(const Hyp& h,float radius,int budget) {
        Reach r; auto e=g.edge(h.id); r.add(e.a,h.s); r.add(e.b,length(e)-h.s);
        while(budget--) {
            int k=-1; float best=radius;
            for(int i=0;i<r.size;++i) if(!r.a[i].done && r.a[i].d<=best) {k=i;best=r.a[i].d;}
            if(k<0) break;
            ++visits; auto& v=r.a[k]; v.done=true;
            g.incident(v.n,[&](int id){ auto f=g.edge(id); float d=v.d+length(f);
                if(d<=radius) r.add(f.a==v.n?f.b:f.a,d);
            });
        }
        return r;
    }
public:
    int nearest=-1,visits=0;
    float nearestMetres=-1;
    explicit Tracker(const G& graph,bool train=true,TrackNoise model={}):g(graph),railMode(train),noise(model) {}
    bool acceptedRail(float t)const{return count && !misses && old[0].verified && last.t==t;}
    bool covarianceAt(float t,float& xx,float& xv,float& vv)const{
        if(!acceptedRail(t))return false;
        auto& h=old[0];xx=h.p00;xv=h.p01;vv=h.p11;
        return xx>0 && vv>0 && xv*xv<=xx*vv;
    }
    bool wideMatch()const{return WideNetwork && count && old[0].remote && old[0].verified;}
    void reset(){count=misses=visits=0;started=standing=false;last={};lastReceived=lastTrain=-1;
        nearest=-1;nearestMetres=-1;cursor={};before.epoch=retainedAt=-1;retainedCount=0;}
    // Close an earlier observation into the current directed-edge
    // hypotheses. Integrate along-track position with five normal
    // quadrature nodes and carry its covariance with speed. The next
    // receiver update transports these moments through the switches.
    template<class Likelihood> bool conditionPast(Likelihood likelihood){
        if(!count || !old[0].verified)return false;
        constexpr float x[]={-2.85697001f,-1.35562618f,0,1.35562618f,2.85697001f};
        constexpr float w[]={.01125741f,.22207592f,.53333333f,.22207592f,.01125741f};
        auto next=old;
        for(int i=0;i<count;++i){
            auto& h=next[i];
            if(!h.verified)continue;
            Component c;
            if(!component(last.t,i,c,{},true))return false;
            float sd=sqrtf(std::max(0.f,h.p00));
            float z=0,m=0,v=0;
            for(unsigned k=0;k<5;++k){
                float p=w[k]*likelihood(c,sd*x[k]);
                if(!(p>0 && std::isfinite(p)))return false;
                z+=p;m+=p*x[k];v+=p*x[k]*x[k];
            }
            m/=z;v=std::max(0.f,v/z-m*m);
            float slope=sd>0?h.p01/sd:0;
            auto edge=g.edge(h.id);
            float len=norm(g.node(edge.b)-g.node(edge.a));
            h.s=std::clamp(h.s+h.dir*sd*m,0.f,len);
            h.v=std::max(0.f,h.v+slope*m);
            h.p00*=v;h.p01*=v;
            h.p11=std::max(0.f,h.p11+slope*slope*(v-1));
            h.cost-=logf(z);
        }
        // Keep equal hypotheses in their original order.
        for(int i=1;i<count;++i){
            Hyp h=next[i];int j=i;
            while(j && next[j-1].cost>h.cost){next[j]=next[j-1];--j;}
            next[j]=h;
        }
        float base=next[0].cost;
        for(int i=0;i<count;++i)next[i].cost-=base;
        old=next;cursor={};before.epoch=-1;
        return true;
    }
    // The sample predates the replay buffer. Condition the oldest
    // checkpoint instead of discarding its entire measurement history.
    // A weak external location may also follow the newest receiver fix.
    // Project in either direction and score the existing beam. Preserve
    // the anchor time, velocity, standing state and graph search window.
    void earlier(Fix fix,bool external=false){
        if(!started || (!external && fix.t>=lastReceived)){update(fix,true);return;}
        auto adjust=[&](auto& beam,int size,float t){
            if(!size || (!external && t<fix.t))return;
            float dt=t-fix.t,dv=dt*noise.acceleration;
            float sigma=std::max(fix.sigma,3.f);
            for(int i=0;i<size;++i){
                auto h=beam[i];
                float speed=fix.speedMeasured && fix.speedOnly>=0?.5f*(h.v+fix.speedOnly):h.v;
                float travel=speed*dt,reached;
                auto p=trace({h.id,h.dir,h.s},-travel,&reached);
                auto delta=p.p-fix.p;
                // At a fork, the distance beyond the last shared point
                // is uncertain too. Long gaps give nearly uniform votes.
                float unknown=travel+reached;
                float extra=fix.speedMeasured && fix.speedOnly>=0?.25f*noise.motion.variance(0,fix.uncertainty):0;
                float var=sigma*sigma+h.p00+dt*dt*(h.p11+dv*dv/3+extra)+unknown*unknown;
                h.cost+=noise.tail*log1pf(dot(delta,delta)/(2*var));
                int j=i;
                while(j && beam[j-1].cost>h.cost){beam[j]=beam[j-1];--j;}
                beam[j]=h;
            }
            float base=beam[0].cost;
            for(int i=0;i<size;++i)beam[i].cost-=base;
        };
        adjust(old,count,last.t);adjust(retained,retainedCount,retainedAt);
        cursor={};before.epoch=-1;
    }
    void update(Fix fix,bool secondReceiver=false) {
        // A second receiver can observe the same instant. Only a matching
        // receiver may replace its provisional position with Doppler.
        if(!secondReceiver && before.epoch>=0 && fix.t==lastReceived && fix.t==before.epoch && fix.speedMeasured){
            old=before.old;last=before.last;standFix=before.standFix;lastReceived=before.received;
            lastTrain=before.train;count=before.count;misses=before.misses;started=before.started;
            standing=before.standing;cursor={};
        }else if(started && (fix.t<lastReceived || (fix.t==lastReceived && !secondReceiver)))return;
        if(!fix.speedMeasured)before={old,last,standFix,lastReceived,lastTrain,fix.t,count,misses,started,standing};
        else before.epoch=-1;
        if(count && old[0].verified){retained=old;retainedCount=count;retainedAt=last.t;}
        lastReceived=fix.t;
        float dt=started?fix.t-last.t:0;
        float speed=norm(fix.velocity);
        // Only independent receiver speed and course can seed the wide network search.
        bool running=fix.speedMeasured && speed>=8;
        if(started && speed<.01f && (!fix.speedMeasured || fix.speedOnly>=.5f)){
            auto prior=predict(fix.t);
            V displacement=fix.p-last.p;float d=norm(displacement);
            bool useful=dt>0 && dt<=3 && d>std::max(5.f,fix.sigma) && d/dt<120;
            V dir=useful?displacement*(1/d):prior.v>0?prior.d:V{};
            float v=fix.speedMeasured?fix.speedOnly:prior.v>0?prior.v:useful?d/dt:0;
            fix.velocity=dir*v;speed=norm(fix.velocity);
        }
        auto quality=fix.speedMeasured?fix.uncertainty:MotionQuality{};
        float seedVar=noise.motion.variance(noise.initialMps,quality);
        float measuredVar=noise.motion.variance(noise.doppler,quality);
        float heading=(WideNetwork?noise.bearing(speed):speed>2?3.f:0.f)*noise.motion.alignment(quality,2);
        float keep=WideNetwork?noise.survival(dt):float(dt<=3.f);
        if(!keep){count=0;misses=0;standing=false;lastTrain=-1;}
        bool locked=count && old[0].verified;
        bool stopped=started && dt<=3 && fix.speedMeasured && last.speedMeasured && speed<.5f && norm(last.velocity)<.5f && locked &&
                     norm(fix.p-predict(last.t).p)<std::clamp(3*fix.sigma,10.f,35.f);
        nearest=-1;nearestMetres=-1;visits=0;
        float sigma=std::max(fix.sigma,3.f);
        float power=WideNetwork && stopped && !secondReceiver?-expm1f(-dt/noise.restSeconds):1.f;
        // Keep the receiver's actual covariance. The local card graph bounds
        // the search footprint; it does not bound the position variance.
        float close=std::clamp(4*sigma,25.f,WideNetwork?std::max(65.f,3*sigma):railMode?65.f:120.f);
        // The declared itinerary permits more lateral error than an arbitrary nearby track.
        bool plannedLock=railMode && locked && g.onRoute(old[0].id);
        if(plannedLock && speed>=4 && misses<2 && dt<=2.25f && norm(fix.p-predict(fix.t).p)>300){
            ++misses;return; // one impossible jump onto another railway is still a bad fix
        }
        bool recentTrain=plannedLock && lastTrain>=0 && fix.t-lastTrain<=20;
        bool moving=railMode && (speed>=6 || (recentTrain && speed>=2.2f));
        float network=moving?std::max(close,locked?110.f:75.f):close;
        float radius=moving?std::max(close,plannedLock?240.f:150.f):close;
        bool seek=WideNetwork && railMode && running && (!locked || old[0].remote || misses);
        if(seek)radius=std::max(400.f,radius);
        if constexpr(Conditional)radius=INFINITY;
        float nearest2=radius*radius,beam2=nearest2;
        std::array<Sample,K> samples{}; int n=0;
        g.nearby(fix.p,radius,[&](int id){
            auto e=g.edge(id); V a=g.node(e.a), delta=g.node(e.b)-a;
            float len=norm(delta); if(len<.1f) return;
            V u=delta*(1/len); float projected=dot(fix.p-a,u),s=std::clamp(projected,0.f,len);
            V residual=fix.p-(a+u*s); float d2=dot(residual,residual);
            if(d2>beam2) return;
            if(d2<nearest2 || (d2==nearest2 && (nearest<0 || id<nearest))) { nearest2=d2; nearest=id; }
            float vel=dot(u,fix.velocity), cosA=speed>0?vel/speed:0;
            bool wide=!Conditional && d2>close*close,onPlan=railMode && g.onRoute(id);
            bool remote=!Conditional && d2>network*network && !onPlan;
            if(remote && (!seek || std::abs(projected-s)>std::max(12.f,2*sigma)))return;
            if(wide && (!moving || (speed<6 && !onPlan) || std::abs(cosA)<(d2>network*network?.91f:.85f) || (e.flags&2)))return;
            // A projection clamped to a geometry vertex is only a local
            // minimum if walking onto the next link takes us farther away.
            // Otherwise a straight line acquires one phantom peak per cut.
            // A card cut can produce an extra clamped endpoint for a
            // remote fix too. Check the neighbouring link's eligibility
            // before counting this projection as a separate path.
            if(railMode && (!wide || WideNetwork) && (s==0 || s==len)){
                int node=s==0?e.a:e.b,other=-1,degree=0;
                g.incident(node,[&](int k){++degree;if(k!=id)other=k;});
                if(degree==2 && other>=0 && g.onRoute(other)==onPlan){
                    auto f=g.edge(other);
                    V step=g.node(f.a==node?f.b:f.a)-g.node(node);
                    float size=norm(step);
                    bool eligible=!wide || (size>=.1f && !(f.flags&2) && speed>0 &&
                        std::abs(dot(step,fix.velocity))/(size*speed)>=(remote?.91f:.85f));
                    if(size>=.1f && eligible){
                        float past=dot(fix.p-g.node(node),step);
                        if(past>0)return;
                        // At a true corner both projections can name this
                        // same point. Keep the better heading, then lower ID.
                        float v=speed>2?fabsf(dot(step*(1/size),fix.velocity)):0;
                        float here=speed>2?fabsf(vel):0;
                        if(v>here || (v==here && other<id))return;
                    }
                }
            }
            // A heavy-tailed error model tolerates reflected GNSS signals. It keeps graph continuity competitive.
            float score=power*(noise.tail*std::log1p(d2/(2*sigma*sigma))+heading*(1-cosA*cosA))
                +((e.flags&2)?1.f:0)+(wide?1.f:0)+(onPlan?0.f:.6f)+(remote?3.f:0.f);
            for(int i=0;i<n;++i) if(samples[i].id==id) return;
            int at=0; while(at<n && (samples[at].score<score || (samples[at].score==score && samples[at].id<id))) ++at;
            if(at>=K) return;
            n=std::min(K,n+1); for(int i=n-1;i>at;--i) samples[i]=samples[i-1];
            samples[at]={id,vel<0?-1:1,s,len,score,wide,remote};
            // Heading and track penalties are non-negative. Beyond this
            // distance even a perfect heading cannot enter the beam.
            if constexpr(Conditional)if(n==K && power*noise.tail>0)
                beam2=2*sigma*sigma*expm1f(samples[K-1].score/(power*noise.tail));
        });
        if(nearest>=0)nearestMetres=std::sqrt(nearest2);
        // A stopped train can retain a window reflection. Remember the *raw* stop position to detect a walk away.
        if(plannedLock && fix.speedMeasured && speed<.9f && (recentTrain || standing)){
            float drift=norm(fix.p-(standing?standFix:last.p));
            float margin=std::clamp(3*sigma,25.f,55.f),railError=norm(fix.p-predict(last.t).p);
            if(drift<=(standing?margin:std::max(margin,norm(last.velocity)*dt)) && railError<=240 && (standing || railError>close)){
                if(!standing)standFix=fix.p;
                standing=true;old[0].v=0;last=fix;misses=0;return;
            }
        }
        if(standing){standing=false;lastTrain=-1;}
        if(!WideNetwork && stopped && n){old[0].v=0;last=fix;misses=0;return;}
        std::array<Hyp,K> next{};
        float reset=locked && railMode && speed>=6?noise.lockedCost:noise.resetCost,transition=0;
        if constexpr(WideNetwork){
            if(count){
                float prior=0;
                for(int j=0;j<count;++j)prior+=expf(-old[j].cost);
                float spontaneous=expf(-reset);
                reset=-logf((1-keep)+keep*spontaneous);
                transition=logf(prior)-logf(keep)-log1pf(-spontaneous);
            }
        }
        for(int i=0;i<n;++i) {
            const auto& m=samples[i];
            float resetCost=!WideNetwork && m.wide && locked?std::numeric_limits<float>::infinity():m.score+(count?reset:0.f);
            next[i]={m.id,m.dir,m.s,speed,resetCost,sigma*sigma,0,seedVar,!m.wide,m.remote};
        }
        for(int j=0;n && j<count;++j) {
            const auto& h=old[j]; float expected=(speed+h.v)*.5f*dt;
            auto reach=explore(h,expected+5*sigma+15,(Limit-visits)/(count-j));
            for(int i=0;i<n;++i) {
                const auto& m=samples[i]; auto f=g.edge(m.id);
                float d=m.id==h.id ? std::abs(m.s-h.s) : std::min(reach.dist(f.a)+m.s,reach.dist(f.b)+m.len-m.s);
                if(m.wide && (std::abs(d-expected)>std::max(18.f,2*sigma+.35f*expected) ||
                              (m.id==h.id && (m.s-h.s)*h.dir < -8.f)))continue;
                float z=(d-expected)/(sigma+2);
                float cost=h.cost+m.score+.5f*z*z+transition;
                if constexpr(WideNetwork){if(m.remote){
                    // A steady cross-track bias can survive several fixes. A jump across rails is a new proposal.
                    auto shift=(fix.p-last.p)-(point(m.id,m.s)-point(h.id,h.s));
                    float error=norm(shift)/std::max(15.f,2*sigma+.15f*expected);
                    if(error>2)continue;
                    cost+=.5f*error*error;
                }}
                if(!std::isfinite(cost) || (!WideNetwork && cost>=next[i].cost))continue;
                // Constant-velocity covariance, with acceleration process noise. The
                // local coordinate has its origin at this candidate's measured s.
                float dt2=dt*dt,q=noise.acceleration*noise.acceleration*dt2;
                float A=h.p00+2*dt*h.p01+dt2*h.p11+.25f*q*dt2;
                float B=h.p01+dt*h.p11+.5f*q*dt, C=h.p11+q;
                float err=h.v*dt-d, var=A+sigma*sigma/power;
                float pos=err*(1-A/var), v=h.v-B*err/var;
                C-=B*B/var; B*=1-A/var; A*=1-A/var;
                if(fix.speedMeasured){
                    float r=measuredVar,sv=C+r,dv=speed-v;pos+=B/sv*dv;v+=C/sv*dv;
                    A-=B*B/sv;B*=r/sv;C*=r/sv;
                    if(!quality.speed && speed<.5f)v=0;
                }
                Hyp k{m.id,m.dir,std::clamp(m.s+m.dir*pos,0.f,m.len),std::max(0.f,v),cost,A,B,C,true,m.remote};
                if constexpr(WideNetwork){if(m.remote){k.fixes=uint8_t(std::min(255,int(h.fixes)+1));k.travel=h.travel+d;
                    k.verified=k.fixes>=4 && k.travel>=80;
                }}
                if constexpr(WideNetwork)combine(next[i],k);else next[i]=k;
            }
        }
        int viable=0;for(int i=0;i<n;++i)if(std::isfinite(next[i].cost))next[viable++]=next[i];n=viable;
        if(!n && railMode && locked && speed>=4 && misses<2 && dt<=2.25f && (plannedLock || norm(fix.p-predict(fix.t).p)<=190)){
            ++misses;return; // preserve the time of the last accepted rail fix
        }
        last=fix;started=true;misses=0;
        for(int i=1;i<n;++i) {
            auto h=next[i];int j=i;
            while(j && (next[j-1].cost>h.cost || (next[j-1].cost==h.cost && next[j-1].id>h.id))) {
                next[j]=next[j-1];--j;
            }
            next[j]=h;
        }
        if(n) { float best=next[0].cost; for(int i=0;i<n;++i) next[i].cost-=best; }
        if constexpr(WideNetwork){if(n && next[0].remote && next[0].verified){
            // Adjacent tracks can share a symbol. Equally good, separated railways cannot.
            auto p=point(next[0].id,next[0].s);
            for(int i=1;i<n && next[i].cost<3;++i)if(norm(point(next[i].id,next[i].s)-p)>45){next[0].verified=false;break;}
        }}
        old=next; count=n;
        if(railMode && n && old[0].verified && speed>=6 && g.onRoute(old[0].id))lastTrain=fix.t;
    }
    Pose predict(float t) const {
        float age=std::max(0.f,t-last.t), dt=std::min(3.f,age);
        if(!count || !old[0].verified) {
            float v=norm(last.velocity);
            return {last.p+last.velocity*dt,v>0?last.velocity*(1/v):V{1,0},age>3?0:v,-1,age>3?Stale:Free};
        }
        const auto& h=old[0];
        double target=double(h.v)*(railMode?std::min(age,UnassistedSeconds):dt);
        if(cursor.epoch!=last.t || target<cursor.walked)cursor={last.t,h.id,h.dir,h.s,0,false,false};
        return advance(cursor,target,h,age);
    }
    // Query without modifying the prediction cursor. The map can visit a cell
    // behind the mean, then return to the same epoch with identical results.
    bool component(float t,int i,Component& out,TravelLimit limit={},bool atFix=false)const{
        bool lost=!count || !old[0].verified;
        if(i<0 || i>=(lost?retainedCount:count))return false;
        const auto& h=lost?retained[i]:old[i];float epoch=lost?retainedAt:last.t;
        if(!h.verified)return false;
        float age=std::max(0.f,t-epoch);
        Cursor c{epoch,h.id,h.dir,h.s};
        // A branching forecast starts at the observation, before the
        // single-path cursor can encounter a junction or a time limit.
        float travel=atFix?0.f:h.v*std::min(age,railMode?UnassistedSeconds:3.f);
        if(limit.epoch==epoch)travel=std::min(travel,limit.metres);
        auto pose=advance(c,travel,h,age);
        if(limit.epoch==epoch)pose.v=std::min(pose.v,limit.speed);
        if(lost && pose.state==Tracked)pose.state=Coasting;
        out={{c.id,c.dir,float(c.s)},pose,age,h.v,h.cost,h.p00,h.p01,h.p11,float(c.walked)};
        return true;
    }
    // Express b on a's distance axis. Walk only across degree-two nodes:
    // nearby parallel rails and the far side of a switch have their own axes.
    bool relative(Axis a,Axis b,float& zero,int& sign)const{
        if(a.id==b.id){
            zero=(b.s-a.s)*a.dir;sign=b.dir*a.dir;return true;
        }
        auto start=g.edge(a.id);
        for(int side:{1,-1}){
            int dir=a.dir*side,edge=a.id,node=dir>0?start.b:start.a;
            float distance=dir>0?length(start)-a.s:a.s;
            // Keep the search local even on long, unbranched curves.
            for(int hop=0;hop<8 && distance<=250;++hop){
                int next=-1,count=0;
                g.incident(node,[&](int i){if(i!=edge){next=i;++count;}});
                if(count!=1 || next==a.id || (railMode && g.onRoute(edge)!=g.onRoute(next)))break;
                auto segment=g.edge(next);
                dir=segment.a==node?1:-1;
                if(next==b.id){
                    zero=side*(distance+(dir>0?b.s:length(segment)-b.s));
                    sign=side*dir*b.dir;return true;
                }
                edge=next;node=dir>0?segment.b:segment.a;distance+=length(segment);
            }
        }
        return false;
    }
    Pose trace(Axis a,float offset,float* reached=nullptr,TraceSpan* span=nullptr)const{
        Cursor c{last.t,a.id,offset<0?-a.dir:a.dir,a.s};
        if(span){span->room=0;span->sign=offset<0?-1:1;}
        auto pose=advance(c,fabsf(offset),{},0,span);
        if(offset<0)pose.d=pose.d*(-1);
        if(reached)*reached=c.fork?(offset<0?-1:1)*float(c.walked):offset;
        return pose;
    }
private:
    Pose advance(Cursor& c,double target,const Hyp& h,float age,TraceSpan* span=nullptr)const{
        int cycleEdge=-1,cycleDir=0;double cycleAt=0;
        for(;;){
            auto e=g.edge(c.id);V a=g.node(e.a),delta=g.node(e.b)-a;float len=norm(delta);
            if(!(len>0))return {a,{},0,c.id,Stale};
            V u=delta*(1/len);double room=std::max(0.,c.dir>0?len-c.s:c.s),remaining=target-c.walked;
            if(c.fork || remaining<=room){
                if(span && !c.fork){
                    span->walked=c.walked;span->room=room;span->initial=c.s;
                    span->dir=c.dir;span->a=a;span->u=u;
                }
                if(!c.fork){c.s+=c.dir*remaining;c.walked=target;}
                State state=age>UnassistedSeconds?Stale:c.fork?(age>3?Stale:Fork):age>3 && (!railMode || !h.v)?Stale:
                    age>3 || c.provisional || misses || h.remote?Coasting:Tracked;
                return {a+u*float(c.s),u*float(c.dir),c.fork || state==Stale?0:h.v,c.id,state};
            }
            int end=c.dir>0?e.b:e.a,other=-1,choices=0,planned=-1,matches=0;
            g.incident(end,[&](int k){if(k!=c.id){other=k;++choices;if(railMode && g.onRoute(k)){planned=k;++matches;}}});
            c.walked+=room;c.s=c.dir>0?len:0;
            if(railMode && g.onRoute(c.id)){
                if(matches==1){c.provisional|=choices>1;other=planned;choices=1;}
                else choices=0; // the declared itinerary ends here or the continuation is ambiguous
            }
            if(choices!=1){c.fork=true;continue;}
            c.id=other;auto f=g.edge(other);c.dir=f.a==end?1:-1;c.s=c.dir>0?0:length(f);
            // Handle an unbranched closed loop in one traversal even after a long pause in painting.
            if(cycleEdge<0){cycleEdge=c.id;cycleDir=c.dir;cycleAt=c.walked;}
            else if(cycleEdge==c.id && cycleDir==c.dir && c.walked>cycleAt){
                c.walked=target-std::fmod(target-c.walked,c.walked-cycleAt);cycleEdge=-1;
            }
        }
    }
};

constexpr int Width=960, Height=540, MapH=504;
struct Camera {
    V centre{},velocity{}; float scale=0,pending=0,proposed=0,since=0,last=0;
    bool update(float t,Pose p) {
        float dt=t-last; last=t;
        float k=scale?1-std::exp(-std::max(0.f,dt)/3):1;
        velocity=velocity+(p.d*p.v-velocity)*k;
        float want=30*std::max(std::abs(velocity.x)/(Width/4),std::abs(velocity.y)/(MapH/4));
        constexpr float zoom[]={1.5,2,2.5,3.2,4,5,6.3,8,10,12.5,16,20,25};
        float rung=zoom[0]; for(float r:zoom) if(std::abs(want-r)<std::abs(want-rung)) rung=r;
        if(scale && std::abs(want/scale-1)<.20f) rung=scale;
        if(rung!=proposed) {proposed=rung;since=t;}
        if(!scale || t-since>=5) pending=proposed;
        if(scale && std::abs(p.p.x-centre.x)<=scale*(Width/4) && std::abs(p.p.y-centre.y)<=scale*(MapH/4)) return false;
        centre=p.p; scale=pending; return true;
    }
};
}
