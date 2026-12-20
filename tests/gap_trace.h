// SPDX-License-Identifier: GPL-3.0-only
// Included inside assist_timing. A read-only probe AFTER the estimator has
// committed its forecast. Never load a route or offer a point to the tracker.
#pragma once
static void gapTrace(const MapEstimate& e,unsigned leg,const Target& ref){
    const auto& j=*binding::cardRide;
    auto& p=binding::cardRide->passage;
    const auto* d=e.density();
    float east=phone::eastScale(ref.xy);
    auto distance=[&](field::V xy){auto v=xy-ref.xy;return hypotf(east*v.x,v.y);};
    float resident=INFINITY;
    if(binding::cardNet)if(auto g=binding::cardNet->residentRails()){
        auto x=g->ground(ref.xy);
        g->nearby(x,INFINITY,[&](int i){
            auto link=g->edge(i);auto a=g->node(link.a)-x,v=g->node(link.b)-g->node(link.a);
            auto t=std::clamp(-field::dot(a,v)/field::dot(v,v),0.f,1.f);
            resident=std::min(resident,field::norm(a+v*t));
        });
    }
    float nearest=INFINITY,call=INFINITY,routeMass=0,local=0,waiting=0;
    // Only a reporting scale. Integrate a soft spatial agreement for each
    // path without imposing any acceptance radius on the estimator.
    auto agreement=[&](float x){float z=x/hypotf(35,ref.sigma);return 1/(1+z*z);};
    for(unsigned k=0;k<p.branches();++k){
        auto& b=p.branch(k);auto key=b.trip.selected;
        auto plan=b.plan();
        float metres=routeDistance(p,ref.xy,k),mass=0;
        for(unsigned i=0;i<plan.n;++i)if(!(plan.flags(i)&2))
            call=std::min(call,distance(p.trace({int(k),1,0},plan.stop(i).chain).p));
        if(d && e.axes.dated)for(unsigned i=0;i<d->n;++i)
            if(!e.axes.plane(i) && !e.axes.local(i) && e.axes.origin[i].id==int(k))mass+=d->paths[i].mass/d->total;
        if(mass>0)nearest=std::min(nearest,metres);
        routeMass+=mass*agreement(metres);
        printf("Branch %u %lld %u %u %.8g %.8g %.2f\n",leg,(long long)ref.utc,unsigned(key.run),key.date,
               p.probability(k),mass,metres);
    }
    if(d)for(unsigned i=0;i<d->n;++i){
        auto& row=d->paths[i];float mass=row.mass/d->total;
        waiting+=mass*row.atStop;
        if(e.axes.plane(i) || (e.axes.dated && !e.axes.local(i)))continue;
        // Inspect the entire retained road from the anchor, also behind
        // the support of the current progress law. A road may end at a
        // switch. Step by less than distance to skip distant track safely.
        float metres=INFINITY,hi=row.high;
        float lo=std::min(row.low,-e.axes.origin[i].s);
        if(e.axes.origin[i].id< -1)e.axes.at(i,1.e7f,&hi);
        for(float s=lo;;){
            float r=distance(e.axes.at(i,s).p);metres=std::min(metres,r);
            if(s>=hi)break;
            s=std::min(hi,s+std::max(5.f,.7f*r));
        }
        if(mass>0)nearest=std::min(nearest,metres);
        local+=mass*agreement(metres);
    }
    printf("Gap %u %lld %u %.2f %.2f %.2f %.8g %.8g %.8g\n",leg,(long long)ref.utc,
           unsigned(j.connection.active),resident,nearest,call,routeMass,local,waiting);
}
