// SPDX-License-Identifier: GPL-3.0-only
// Counterfactual for the area component of the badge posterior. All samples
// are from one onboard receiver. The comparison never sets the rail mass.
#pragma once
namespace rest_replay {
using Vec=field::V;
static float square(float x){return x*x;}
static float norm2(Vec d){return field::dot(d,d);}
struct Noise {
    float biasM=25,biasS=180,standS=180,prior=.08f,sharedS=6;
    float slowMps=.55f,slowOdds=8,departMps=2,whiteM=3;
};
// Per axis: constant true position x and a slowly changing receiver bias b.
// Their negative covariance matters. The first reading locates x+b much
// better than x. A long silence removes that cancellation.
struct Rest {
    Vec x{},b{};
    float xx=0,xb=0,bb=0;
    void start(Vec z,float variance,const Noise& n){
        x=z;b={};bb=square(n.biasM);xx=variance+bb;xb=-bb;
    }
    void advance(float dt,const Noise& n){
        float a=expf(-dt/n.biasS);b=b*a;xb*=a;
        bb=square(a)*bb+(1-square(a))*square(n.biasM);
    }
    float observed()const{return std::max(0.f,xx+bb+2*xb);}
    void condition(Vec z,float variance){
        float s=observed()+variance,dx=xx+xb,db=bb+xb;
        auto delta=z-(x+b);
        x=x+delta*(dx/s);b=b+delta*(db/s);
        xx=std::max(0.f,xx-dx*dx/s);xb-=dx*db/s;bb=std::max(0.f,bb-db*db/s);
    }
    // Moment match the two stand histories, with half the trace as
    // the isotropic variance. Retain the position/bias cross moment.
    void merge(const Rest& other,float p){
        Vec a=x-other.x,d=b-other.b;
        float q=1-p,between=.5f*p*q;
        xx=p*xx+q*other.xx+between*norm2(a);
        xb=p*xb+q*other.xb+between*field::dot(a,d);
        bb=p*bb+q*other.bb+between*norm2(d);
        x=other.x+a*p;b=other.b+d*p;
    }
};
struct Belief {
    Noise noise;
    Rest stand;
    float probability=0;
    uint32_t at=0;
    bool started=false;
    void observe(const RideReading& r,const Connection& before){
        float variance=square(r.sigma)+square(noise.whiteM);
        Rest enter;enter.start(r.raw,variance,noise);
        float dt=started?uint32_t(r.tick-at)*.001f:0;
        float survive=started?expf(-dt/noise.standS):0;
        float same=probability*survive,fresh=noise.prior*(1-survive),move=1-same-fresh;
        float power=started?-expm1f(-dt/noise.sharedS):1.f;
        if(started){
            if(!dt)return;
            stand.advance(dt,noise);
            // Compare the same observation on the earlier stand and on
            // the travelling component. Polynomial tails allow recovery.
            float a=stand.observed()+variance;
            float b=before.variance+variance+square(before.noise.sharedMetres)+
                    square(before.growth(dt))+square(noise.departMps*dt);
            float l=norm2(r.raw-(stand.x+stand.b)),m=norm2(r.raw-before.expected(dt));
            float ratio=(b/a)*square((1+m/(4*b))/(1+l/(4*a)));
            same*=powf(ratio,power);
            stand.condition(r.raw,variance);
            stand.merge(enter,same/(same+fresh));
        }else stand=enter;
        float stop=same+fresh;
        if(std::isfinite(r.kmh) && r.kmh>=0){
            float v=r.kmh/(3.6f*noise.slowMps);
            stop*=powf(noise.slowOdds/square(1+v*v),power);
        }
        probability=stop/(stop+move);started=true;at=r.tick;
    }
    Connection prediction(const Connection& travel,uint32_t now,bool receiver)const{
        if(!started)return travel;
        float dt=uint32_t(now-at)*.001f,p=probability*expf(-dt/noise.standS);
        auto s=stand;s.advance(dt,noise);
        auto fixed=receiver?s.x+s.b:s.x;
        float rest=receiver?s.observed():s.xx;
        auto moving=travel.expected(dt);
        float var=travel.variance+square(travel.noise.sharedMetres)+square(travel.growth(dt));
        Connection result=travel;result.epoch=now;result.velocity={};result.noise.sharedMetres=0;
        result.centre=moving+(fixed-moving)*p;
        result.variance=p*rest+(1-p)*var+.5f*p*(1-p)*norm2(fixed-moving);
        return result;
    }
};
static void check(){
    Belief b;Connection c;RideReading r{};r.sigma=6;r.kmh=0;r.tick=100;
    for(int i=0;i<60;++i){r.tick+=1000;b.observe(r,c);c.observe(r);}
    assert(b.probability>.9f && b.stand.observed()<b.stand.xx);
    float odds=b.probability;r.kmh=10;r.tick+=1000;b.observe(r,c);c.observe(r);
    assert(b.probability<odds && b.probability>.5f);
    assert(b.prediction(c,r.tick,true).variance<b.prediction(c,r.tick,false).variance);
    for(int i=0;i<15;++i){r.tick+=1000;r.raw.x+=15;r.course={1,0};r.kmh=54;b.observe(r,c);c.observe(r);}
    assert(b.probability<.01f);
    for(int i=0;i<90;++i){r.tick+=1000;r.kmh=0;b.observe(r,c);c.observe(r);}
    assert(b.probability>.9f);
    auto stale=b.prediction(c,r.tick+3600000,true);
    assert(field::norm(stale.centre-c.expected(3600))<.01f);
}
static int run(bool departures=false){
    check();
    auto samples=mobility_replay::readSamples();
    if(samples.empty())return 1;
    atlas.beginFrame();assert(atlas.open(dem));end();
    binding::sdOnly=binding::replay.running=true;binding::view=View::Rail;
    // Rebuild every departure trial from the same raw input. Its geometry
    // cache can change the next SD request, even with no position update.
    for(bool paused:{false,true})for(unsigned arm=0;arm<(departures?5u:1u);++arm){
        using namespace binding;
        cardRide.reset();cardNet.reset();hasFix=awayFromGraph=awayFromTable=false;receiverCentre={};
        assert(allocateJourney());auto& area=cardRide->connection;
        if(paused)cardRide->changeMode(samples.front().r.tick);
        Belief drift,white;white.noise.biasM=0;
        for(auto& sample:samples){
            auto& r=sample.r;
            if(!sample.age){
                white.observe(r,area);drift.observe(r,area);
                receiverCentre=r.raw;hasFix=true;cardObserve(r,false);
                if(!paused)assist_timing::settle(r.tick);
                continue;
            }
            auto original=area;
            assist_timing::Target label{int64_t(r.utc)*1000,r.raw,r.sigma,true};
            for(unsigned i=arm;i<(departures?arm+1:4u);++i){
                if(departures){
                    constexpr ridebook::DepartureNoise trial[]={{},{.45f},{.8f},{},ridebook::departureTrial()};
                    if(cardNet)cardNet->departureNoise(timedPath()?trial[0]:trial[i]);
                }else if(i==1)area=white.prediction(original,r.tick,false);
                else if(i>=2)area=drift.prediction(original,r.tick,i==3);
                MapEstimate e;ridebook::PositionDensity law;
                cardPosition(e,law,r.tick);
                printf("%s %u %u %u %u %.7f %.7f",departures?"Stand":"Rest",unsigned(paused),i,r.tick,sample.age,
                       white.probability,drift.probability);
                assist_timing::score(e,label,-1);
            }
            area=original;
        }
    }
    return 0;
}
}
