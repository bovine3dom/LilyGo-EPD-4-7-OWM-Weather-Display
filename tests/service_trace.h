// SPDX-License-Identifier: GPL-3.0-only
// In namespace assist_timing. These sinks have no service labels. Join
// the rider diary in a separate process after producing every forecast.
#pragma once
static void proposals(unsigned leg,const FlightRow& row){
    if(row.kind==FlightRow::Search)
        printf("Pool %u %u %u %u %d\n",leg,row.date,row.sigma,row.age,row.chain);
    if(row.kind!=FlightRow::Offers)return;
    for(unsigned i=0;i<row.listed;++i){
        uint32_t key[2];
        std::memcpy(key,reinterpret_cast<const uint8_t*>(&row)+24+15*i,sizeof key);
        printf("Proposal %u %u %u %u %u\n",leg,row.date,row.flags,key[0],key[1]);
    }
}
static void components(unsigned leg,unsigned query,const MapEstimate& e,const Target& ref){
    const auto& j=*binding::cardRide;
    printf("Roster %u %lld %u %u %u\n",leg,(long long)ref.utc,query,j.passage.branches(),j.page.n);
    if(!e.visible() || e.axes.graph!=&j.passage || !e.axes.dated)return;
    // Partition the actual projection. Combine both departure phases and
    // all physical alignments for a dated train. Keep graph/area probability
    // in the denominator of its mass, outside its conditional score.
    struct Point {float x,y,p;};
    struct Group {ridebook::RunKey key;std::vector<Point> points;double mass=0,x=0,y=0;};
    Group g[MapAxes::Services]{};
    unsigned n=0;
    bool ok=forecastPoints(e,[&](unsigned i,float s){return e.axes.at(i,s).p;},
        [&](unsigned i,float x,float y,float p){
            if(e.axes.plane(i) || e.axes.local(i))return true;
            auto key=e.axes.route(i).key;
            unsigned k=0;
            while(k<n && !ridebook::sameRun(g[k].key,key))++k;
            if(k==n){assert(n<MapAxes::Services);g[n++].key=key;}
            auto& a=g[k];a.points.push_back({x,y,p});
            a.mass+=p;a.x+=double(p)*x;a.y+=double(p)*y;
            return true;
        });
    assert(ok);
    for(unsigned i=0;i<n;++i){
        auto& a=g[i];assert(a.mass>0);
        // Use the conditional spatial mean as the fixed disk centre. This
        // defines the rank even for two different railway chainage axes.
        double x=a.x/a.mass,y=a.y/a.mass,rank=0;
        double radius=hypot(ref.xy.x-x,ref.xy.y-y)/ref.sigma;
        ridebook::EnergyCloud<FlightForecast::Capacity> cloud;
        for(auto p:a.points){
            auto w=p.p/a.mass;
            rank+=w*range_replay::disk(radius,hypot(p.x-x,p.y-y)/ref.sigma);
            assert(cloud.add(p.x,p.y,w));
        }
        auto v=cloud.score(ref.xy.x,ref.xy.y,ref.sigma);assert(v.valid());
        printf("Component %u %lld %u %u %.9g %.5f %.8f\n",leg,(long long)ref.utc,
               unsigned(a.key.run),a.key.date,a.mass,v.observed,rank);
    }
}
