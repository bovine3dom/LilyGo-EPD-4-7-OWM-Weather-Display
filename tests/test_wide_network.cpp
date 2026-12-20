// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/field_atlas/tracker.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace field;
struct Tracks {
    std::vector<V> nodes;std::vector<Edge> edges;
    void line(float y,unsigned flags=0){int a=nodes.size();for(int i=0;i<16;++i){nodes.push_back({i*120.f,y});if(i)edges.push_back({a+i-1,a+i,uint8_t(flags)});}}
    V node(int i)const{return nodes[i];} Edge edge(int i)const{return edges[i];} bool onRoute(int)const{return false;}
    template<class F> void nearby(V,float,F f)const{for(unsigned i=0;i<edges.size();++i)f(i);}
    template<class F> void incident(int n,F f)const{for(unsigned i=0;i<edges.size();++i)if(edges[i].a==n || edges[i].b==n)f(i);}
};
static Fix obs(int t,float y=215){return {float(t),{80.f+25*t,y},{25,0},5,true,25};}
int main(){
    Tracks main;main.line(0);Tracker<Tracks,true> train(main);Tracker<Tracks> original(main);
    for(int t=0;t<=18;++t){auto z=obs(t);original.update(z);train.update(z);auto p=train.predict(t);
        assert(original.predict(t).edge<0 && train.visits<=64);
        assert(train.acceptedRail(t)==(t>=4) && !train.acceptedRail(t+1));
        if(t<4)assert(p.edge<0);
        else assert(p.edge>=0 && p.state==Coasting && p.p.y==0 && std::abs(p.p.x-z.p.x)<1);
        for(int j=0;j<20;++j)assert(train.predict(t).edge==p.edge);}
    assert(std::abs(train.predict(23).p.x-obs(23).p.x)<1); // in a gap, stay on connected rail
    train.update(obs(24,2));assert(train.predict(24).state==Tracked); // a new close fix takes priority
    train.reset();auto first=obs(0);train.update(first);for(int i=0;i<20;++i){train.update(first);assert(train.predict(0).edge<0);}
    TrackNoise noise;
    assert(noise.survival(3.24f)>noise.survival(3.26f) && noise.survival(3.26f)>.7f);
    assert(noise.survival(3.24f)-noise.survival(3.26f)<.01f);
    assert(noise.survival(7)<.05f && noise.bearing(1)<noise.bearing(10));
    auto bridge=[&](float seconds){
        Tracker<Tracks,true> t(main);
        t.update(obs(0,0));auto z=obs(0,0);z.t=seconds;z.p.x+=seconds*25+8;t.update(z);
        float xx,xv,vv;assert(t.covarianceAt(seconds,xx,xv,vv));
        return t.predict(seconds).p.x-z.p.x;
    };
    float left=bridge(3.24f),right=bridge(3.26f);
    assert(left<0 && right<0 && std::abs(left-right)<.1f && std::abs(bridge(30))<.01f);
    // UART timing at the edge of a three-second cadence preserves evidence. A longer gap reseeds.
    train.reset();for(int i=0;i<5;++i){auto z=obs(i*3);z.t=1000+i*3.01f;train.update(z);}
    assert(train.wideMatch());auto resume=obs(19);resume.t=1019;train.update(resume);assert(!train.wideMatch());
    // Two distant, equally supported lines. A new measurement next to either one resolves the choice.
    Tracks fork;fork.line(0);fork.line(430);Tracker<Tracks,true> branches(fork);
    for(int t=0;t<25;++t){branches.update(obs(t));assert(branches.predict(t).edge<0);}
    branches.update(obs(25,429));assert(branches.predict(25).state==Tracked && branches.predict(25).p.y==430);
    // Farther than the search, a siding, an unsupported speed, and a crossing course cannot acquire a rail.
    Tracks yard;yard.line(0,2);Tracker<Tracks,true> siding(yard);
    for(int test=0;test<6;++test){train.reset();for(int t=0;t<10;++t){auto z=obs(t);
        if(test==0)z.p.y=600;
        if(test==1)z.velocity={0,25};
        if(test==2)z.speedMeasured=false;
        if(test==3)z.p.y+=(t%2)*100;
        if(test==4){z.velocity={};z.speedOnly=25;}
        if(test==5){z.p.x=300;z.velocity={};z.speedOnly=0;}
        train.update(z);assert(train.predict(t).edge<0);siding.update(obs(t));assert(siding.predict(t).edge<0);}}
    // The automatic area branch owns the rail-versus-off-rail choice.
    // A first oblique sample can support both parallel lines, including
    // a line outside the former search radius. A new fix can resolve it.
    Tracker<Tracks,true,true> conditional(fork);Component a,b;
    conditional.update(obs(0,200));
    assert(conditional.component(0,0,a) && conditional.component(0,1,b));
    assert(a.mean.p.y==0 && b.mean.p.y==430 && b.cost>0 && b.cost<2);
    // Closing a delayed likelihood can favour the other parallel track
    // and shift its position. A failed vote leaves the beam untouched.
    auto likelihood=[](const Component& c,float x){
        return (c.mean.p.y>0?5.f:1.f)*expf(.025f*x);
    };
    float along=b.mean.p.x;
    assert(conditional.conditionPast(likelihood));
    assert(conditional.component(0,0,a) && a.mean.p.y==430 && a.mean.p.x>along);
    assert(a.xx>0 && a.vv>0 && a.xx*a.vv>=a.xv*a.xv);
    assert(!conditional.conditionPast([](const Component& c,float){return c.mean.p.y>0?2.f:NAN;}));
    assert(conditional.component(0,0,b) && a.cost==b.cost && a.mean.p.x==b.mean.p.x);
    assert(conditional.conditionPast([](const Component& c,float){return c.mean.p.y>0?.01f:1.f;}));
    assert(conditional.component(0,0,a) && a.mean.p.y==0);
    conditional.update(obs(20,429));
    assert(conditional.component(20,0,a) && a.mean.p.y==430);
    conditional.reset();auto weak=obs(0,1200);weak.sigma=600;weak.velocity={15,16};
    conditional.update(weak);
    assert(conditional.component(0,0,a) && a.mean.p.y==430 && a.xx>=360000);
    assert(conditional.component(0,1,b) && b.mean.p.y==0 && b.cost>0);
    // Two platform tracks 4 m apart are one location for a hollow marker. Actual stop evidence stays separate.
    Tracks station;station.line(0);station.line(4);Tracker<Tracks,true> pair(station);
    for(int t=0;t<10;++t)pair.update(obs(t));
    auto v=pair.predict(9);assert(v.state==Coasting && (v.p.y==0 || v.p.y==4));
    std::puts("Wide network: coherent motion, real epochs, empty chart, competing lines, sidings, crossing, station and reacquisition passed.");
}
