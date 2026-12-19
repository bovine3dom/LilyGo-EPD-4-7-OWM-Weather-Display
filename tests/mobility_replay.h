// SPDX-License-Identifier: GPL-3.0-only
// Included by the host SD binding after rail_range_replay.h. Feed measured
// badge positions only. Scoring uses a future receiver report exactly once.
namespace mobility_replay {
using range_replay::Summary;
struct Sample {RideReading r;unsigned age;};
static std::vector<Sample> readSamples(){
    std::vector<Sample> samples;
    unsigned tick,utc,tod,age;int x,y,sigma,speed,course;
    while(std::cin>>tick>>utc>>tod>>x>>y>>sigma>>speed>>course>>age){
        RideReading r{};
        r.raw={float(x),float(y)};r.tick=tick;r.utc=utc;r.tod=tod;r.sigma=sigma;
        r.latE5=lround(RailChart::latitude(r.raw)*1e5);r.lonE5=lround(RailChart::longitude(r.raw)*1e5);
        r.kmh=speed<0?NAN:speed*.36f;
        if(course>=0)r.course={sinf(course*.0174532925f),cosf(course*.0174532925f)};
        samples.push_back({r,age});
    }
    if(!std::cin.eof())samples.clear();
    return samples;
}
static int compare(){
    auto samples=readSamples();
    if(samples.empty())return 1;
    atlas.beginFrame();assert(atlas.open(dem));end();
    binding::sdOnly=binding::hasFix=true;binding::view=View::Rail;
    for(bool paused:{false,true}){
        binding::cardRide.reset();binding::cardNet.reset();
        binding::awayFromGraph=binding::awayFromTable=false;
        assert(binding::allocateJourney());
        if(paused)binding::cardRide->changeMode(samples.front().r.tick);
        struct Bin {Summary full,partial;unsigned missing=0;};
        constexpr unsigned seconds[]={0,5,15,30,60,90};
        Bin bins[6];
        for(auto& sample:samples){
            auto& r=sample.r;
            if(!sample.age){
                binding::receiverCentre=r.raw;
                binding::cardObserve(r,false);
                binding::cardWork(r.tick);
                continue;
            }
            // Keep the receiver centre, graph, candidate list and station
            // visits at the last input. Query the host clock at the target.
            binding::cardWork(r.tick);
            MapEstimate e;ridebook::PositionDensity law;
            binding::cardPosition(e,law,r.tick);
            unsigned k=std::find(seconds,seconds+6,sample.age)-seconds;assert(k<6);
            if(!e.visible()){++bins[0].missing;++bins[k].missing;continue;}
            ridebook::EnergyCloud<FlightForecast::Capacity> cloud;
            double mx=round(e.pose.p.x),my=round(e.pose.p.y);
            double radius=hypot(mx-r.raw.x,my-r.raw.y)/r.sigma,rank=0,mass=0;
            assert(forecastPoints(e,[&](unsigned i,float s){return e.axes.at(i,s).p;},
                [&](unsigned,float a,float b,float w){
                    rank+=w*range_replay::disk(radius,hypot(mx-a,my-b)/r.sigma);
                    mass+=w;return cloud.add(a,b,w);
                }));
            assert(fabs(mass-1)<.00011);
            auto result=cloud.score(r.raw.x,r.raw.y,r.sigma);assert(result.valid());
            for(unsigned i:{0u,k}){
                auto& bin=bins[i];
                (law.partial?bin.partial:bin.full).add({result.observed,rank/mass,law.partial});
            }
        }
        if(!bins[0].full.n && !bins[0].partial.n && !bins[0].missing)return 1;
        for(unsigned i=0;i<6;++i){
            auto& b=bins[i];
            printf("%s %u s (0 = all): %u missing\n",paused?"Between trains":"Automatic",seconds[i],b.missing);
            b.full.report("Complete");b.partial.report("Partial");
        }
    }
    return 0;
}
}
