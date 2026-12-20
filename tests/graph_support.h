// SPDX-License-Identifier: GPL-3.0-only
// Included inside range_replay. Inspect a committed forecast while its graph
// is resident. The target never selects a tile, branch or measurement.
#pragma once
constexpr ridebook::EpisodeNoise searchCycle{900,60,.35f};
struct GraphSupport {
    bool loaded=false,path=false,cell=false;
    float ahead=0,behind=0,omitted=0;

    template<class Distance> void inspect(const ridebook::PositionDensity::Path& p,float total,
                                          float start,float end,float radius,Distance distance){
        float first=INFINITY,last=-INFINITY;
        auto scan=[&](float lo,float hi,bool positive){
            // Along-track distance bounds the change in range to the target.
            // Near a crossing, sample every two metres and include both ends.
            for(float s=lo;;){
                float gap=distance(s)-radius;
                if(gap<=0){
                    first=std::min(first,s);last=std::max(last,s);
                    path=true;cell|=positive;
                }
                if(s>=hi)break;
                s=std::min(hi,s+std::max(2.f,.75f*fabsf(gap)));
            }
        };
        scan(start,p.low,false);
        for(int i=0;i<ridebook::MotionLaw::Cells;++i)scan(p.x[i],p.x[i+1],p.law.mass(i)>0);
        scan(p.high,end,false);
        // On a loop, consider every passage. A station atom on the boundary
        // belongs to the neighbourhood. Other paths keep their original mass.
        if(first<=last){
            ahead+=p.mass/total*(1-p.below(last,true));
            behind+=p.mass/total*p.below(first);
        }
    }
    void measure(const Network& net,const MapEstimate& e,const ridebook::PositionDensity& law,const Target& ref){
        auto g=net.residentRails();assert(g);
        auto q=g->ground(ref.xy);
        float radius=100+3*ref.sigma; // same reporting scale as the field gap audit
        omitted=law.omittedMass;
        g->nearby(q,INFINITY,[&](int i){
            if(loaded)return;
            auto link=g->edge(i);auto a=g->node(link.a)-q,v=g->node(link.b)-g->node(link.a);
            float t=std::clamp(-field::dot(a,v)/field::dot(v,v),0.f,1.f);
            loaded=field::norm(a+v*t)<=radius;
        });
        for(unsigned j=0;j<law.n;++j){
            auto& p=law.paths[j];float end;
            e.axes.at(j,1.e7f,&end);
            inspect(p,law.total,std::min(p.low,-e.axes.origin[j].s),end,radius,
                    [&](float s){return field::norm(g->ground(e.axes.at(j,s).p)-q);});
        }
    }
};
struct MotionSummary {
    Summary scores;
    unsigned partial=0,miss=0,loaded=0,path=0,cell=0,ahead=0,behind=0;
    double omitted=0;
    void add(Score s,GraphSupport g){
        scores.add(s);partial+=s.partial;omitted+=g.omitted;
        if(s.rank<=.90)return;
        ++miss;loaded+=g.loaded;path+=g.path;cell+=g.cell;
        ahead+=g.ahead>.5f;behind+=g.behind>.5f;
    }
    void report(const char* label){
        if(!scores.n)return;
        scores.report(label);
        printf("  partial %u, mean omitted prior %.2f%%; outside 90%%: %u, loaded %u, path %u, cell %u, ahead %u, behind %u\n",
               partial,100*omitted/scores.n,miss,loaded,path,cell,ahead,behind);
    }
};
struct MotionPair {
    Summary prior[2];
    MotionSummary arms[2];
    unsigned attempted=0,missing[2]{},partial=0;
    struct Result {Score before,after;GraphSupport support;bool valid=false;};
    void add(const Result (&pair)[2]){
        ++attempted;
        for(unsigned k=0;k<2;++k)missing[k]+=!pair[k].valid;
        if(!pair[0].valid || !pair[1].valid)return;
        bool incomplete=false;
        for(unsigned k=0;k<2;++k){
            auto& r=pair[k];
            incomplete|=r.before.partial || r.after.partial;
            prior[k].add(r.before);arms[k].add(r.after,r.support);
        }
        partial+=incomplete;
    }
    unsigned report(unsigned age,unsigned group){
        if(!attempted)return 0;
        const char* labels[]={"no usable burst","burst","burst subset without a phone fix"};
        printf("Age %u–%u s, %s: %u seeds, missing %u/%u, partial in either %u\n",
               age,age+29,labels[group],attempted,missing[0],missing[1],partial);
        if(group){
            prior[0].report("Control, burst withheld");
            prior[1].report("Interruption, burst withheld");
        }
        arms[0].report("Control");arms[1].report("Interruption");
        return arms[0].scores.n;
    }
};
static void checkSupport(){
    ridebook::PositionDensity law;
    law.add({},100,0,1,true); // point mass at a stop
    auto test=[&](auto distance){
        GraphSupport g;
        g.inspect(law.paths[0],law.total,0,200,4,distance);
        return g;
    };
    auto stop=test([](float s){return fabsf(s-100);});
    assert(stop.cell && stop.path && !stop.ahead && !stop.behind);
    auto passed=test([](float s){return fabsf(s-20);});
    assert(passed.path && !passed.cell && passed.ahead==1);
    auto approaching=test([](float s){return fabsf(s-180);});
    assert(approaching.path && !approaching.cell && approaching.behind==1);
    auto loop=test([](float s){return fabsf(fabsf(s-100)-80);});
    assert(loop.path && !loop.cell && !loop.ahead && !loop.behind);
    assert(!test([](float){return 20.f;}).path);
    MotionPair pair;
    MotionPair::Result results[2];results[0].valid=true;
    pair.add(results);
    assert(pair.missing[1]==1 && !pair.arms[0].scores.n && !pair.prior[0].n);
}
