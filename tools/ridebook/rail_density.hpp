// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_session.hpp"
#include "rail_episode.hpp"

namespace ridebook {
// A restrictive signal or a queue can stop a train between calls. The
// operating regime persists across measurements. A stop itself is a
// shorter event, conditional on that regime and on time to brake.
struct Disruption {
    float base=0,memoryS=1200,occupation=.5f,buildS=90,clearance=0;
    float posterior=0,anchored=0;
    uint32_t at=0;
    EpisodeNoise episodes{};
    float predict(uint32_t now)const{
        if(!base || !at || memoryS<=0)return base;
        return base+(posterior-base)*expf(-.001f*std::max(0,int32_t(now-at))/memoryS);
    }
    float interruption(float seconds)const{
        return seconds>0 && buildS>0?occupation*-expm1f(-seconds/buildS):0;
    }
    void condition(uint32_t now,float disrupted,float total,float unknown,float platform=0){
        if(!base || !(total>0) || (at && int32_t(now-at)<=0))return;
        // A slow rank can describe waiting to board. In that case the
        // new observation says little about an interruption on the line.
        float prior=predict(now);
        disrupted=(1-platform)*disrupted+platform*prior*total;
        posterior=std::clamp((disrupted+prior*unknown)/(total+unknown),0.f,1.f);
        at=now;
    }
};
// Conditional speed on the very same motion cells, in travel order.
// Only a one-service bank needs this scratch space during a receiver update.
struct CellSpeeds {
    struct Moment {float mean=0,variance=0;};
    Moment cells[2][MotionLaw::Cells];
    float disruption=0,interruption=0;
    // In the trajectory trial the lower ranks carry the disruption.
    // Fractionally split the boundary cell. The likelihood already sees
    // both the delay and the slow speed, so omit the old zero-speed mixture.
    float slowTail=0,dependence=0;
    float disruptedGiven(int cell)const{
        float a=MotionLaw::normal(cell),b=MotionLaw::normal(cell+1);
        float fraction=std::clamp((slowTail-a)/(b-a),0.f,1.f);
        return disruption+dependence*(fraction-slowTail);
    }
    Moment moment(unsigned phase,int i)const{
        auto m=cells[phase][i];
        float p=disruption*interruption;
        if(!p)return m;
        return {(1-p)*m.mean,(1-p)*(m.variance+p*m.mean*m.mean)};
    }
    void put(unsigned phase,int i,float a,float b,float independent){
        cells[phase][i]={.5f*(a+b),independent+(a-b)*(a-b)/12};
    }
};
// The posterior in metres along one railway. The marker, profile and map
// integrate these same cells. A stopped train can have a point mass.
struct PositionDensity {
    static constexpr int N=MotionLaw::Cells;
    struct Path {
        RunKey key;
        float chain,sigma,mass,low,high,atStop;
        bool platform,alternate,reverse;
        float x[N+1];
        MotionLaw law;
        // Strict CDF, or inclusive CDF when requested. Repeated coordinates
        // are deliberate: the jump is the probability of being at that stop.
        float below(float s,bool inclusive=false)const{
            if(s<low || (!inclusive && s==low))return 0;
            if(s>high || (inclusive && s==high))return 1;
            int a=0,b=N;
            while(b-a>1){
                int j=(a+b)/2;
                if(x[j]<s || (inclusive && x[j]==s))a=j;else b=j;
            }
            return law.at(a)+law.mass(a)*((s-x[a])/(x[b]-x[a]));
        }
        float secondMoment(float origin)const{
            float sum=0;
            for(int i=0;i<N;++i){
                float a=x[i]-origin,b=x[i+1]-origin;
                sum+=law.mass(i)*(a*a+a*b+b*b)/3;
            }
            return sum;
        }
    };
    static constexpr unsigned Limit=std::max(2*CoastKeys::Limit,2*rail_limits::services+rail_limits::graph+1);
    Path paths[Limit];
    unsigned n=0;
    float total=0;
    bool partial=false;
    // Known fraction outside the resident rail graph or its branch budget.
    // The projected cells describe the conditional distribution that fits.
    float omittedMass=0;
    TrackTable tracks;
    CrossFix crossFix;
    PlatformTracks measuredStop;
    void clear(){n=0;total=0;partial=false;omittedMass=0;tracks={};crossFix={};measuredStop={};}
    void project(RunKey key,const float* position,const MotionLaw& law,float weight,int dir,bool platform,bool alternate,float atStop=0){
        if(!(weight>0) || n>=Limit)return;
        unsigned i=n++;
        while(i && paths[i-1].mass<weight){paths[i]=paths[i-1];--i;}
        auto& p=paths[i];p.key=key;p.mass=weight;p.platform=platform;p.alternate=alternate;p.reverse=dir<0;p.atStop=atStop;
        for(int j=0;j<=N;++j){
            p.x[j]=dir>0?position[j]:position[N-j];
            p.law.cdf[j]=dir>0?law.at(j):1-law.at(N-j);
        }
        p.low=p.x[0];p.high=p.x[N];
        int m=0;while(m+1<N && p.law.at(m+1)<.5f)++m;
        p.chain=p.x[m]+(p.x[m+1]-p.x[m])*((.5f-p.law.at(m))/p.law.mass(m));
        p.sigma=sqrtf(p.secondMoment(p.chain));
        total+=weight;
    }
    // Reference distribution for synthetic rendering and integration tests.
    void add(RunKey key,float chain,float sigma,float weight,bool platform,bool alternate=false){
        if(!std::isfinite(chain) || !std::isfinite(sigma) || sigma<0)return;
        float x[N+1];for(int i=0;i<=N;++i)x[i]=chain+MotionLaw::z(i)*sigma;
        project(key,x,{},weight,1,platform,alternate);
    }
    float below(float s,bool inclusive=false)const{
        float sum=0;
        for(unsigned j=0;j<n;++j)sum+=paths[j].mass*paths[j].below(s,inclusive);
        return total?sum/total:0;
    }
    // Each dwell is a point in the along-track marginal. Split its mass
    // across real track alternatives only when projecting into map space.
    float atom(float chain)const{return std::max(0.f,below(chain,true)-below(chain));}
    TrackLaw platforms(float chain)const{
        if(measuredStop.count() && measuredStop.chain()==chain)return {measuredStop,crossFix};
        return {tracks.at(chain),crossFix};
    }
    template<class F> void eachStop(F f)const{
        tracks.each(f);
        if(measuredStop.count())f(measuredStop);
    }
    // Probability in the pixel interval [lo,hi). This also works for atoms.
    float probability(float lo,float hi)const{
        float sum=0;
        for(unsigned j=0;j<n;++j){
            const auto& p=paths[j];if(hi<=p.low || lo>p.high)continue;
            sum+=p.mass*(p.below(hi)-p.below(lo));
        }
        return total?sum/total:0;
    }
    float density(float s,float width=1)const{
        return probability(s-width*.5f,s+width*.5f)/width;
    }
    float peak(float width=1)const{
        float top=0;
        for(unsigned i=0;i<n;++i)for(float s:paths[i].x)top=std::max(top,density(s,width));
        return top;
    }
    template<class Include> float medianOf(Include include,float weight)const{
        if(!(weight>0))return NAN;
        float a=INFINITY,b=-INFINITY;
        unsigned count=0,last=0;
        for(unsigned j=0;j<n;++j)if(include(j)){
            a=std::min(a,paths[j].low);b=std::max(b,paths[j].high);
            last=j;++count;
        }
        if(!count)return NAN;
        if(count==1)return paths[last].chain;
        auto left=[&](float s){
            float sum=0;
            for(unsigned j=0;j<n;++j)if(include(j))sum+=paths[j].mass*paths[j].below(s,true);
            return sum/weight;
        };
        // Lower median: on an exact tie choose a supported endpoint, never
        // the midpoint of an empty stretch of track.
        for(int k=0;k<32;++k){
            float s=.5f*(a+b);
            if(s==a || s==b)break;
            if(left(s)<.5f)a=s;else b=s;
        }
        return left(a)>=.5f?a:b;
    }
    float median()const{return medianOf([](unsigned){return true;},total);}
    // Include both edges: a train at a platform can have a point mass.
    float nearby(float centre)const{
        if(partial || !(total>0) || !std::isfinite(centre))return NAN;
        return below(centre+25,true)-below(centre-25);
    }
    float spread(float centre)const{
        float sum=0;for(unsigned i=0;i<n;++i)sum+=paths[i].mass*paths[i].secondMoment(centre);
        return total?sqrtf(sum/total):0;
    }
};
}
