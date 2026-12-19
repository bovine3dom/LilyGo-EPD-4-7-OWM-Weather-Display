// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "rail_density.hpp"

namespace ridebook {
// Expected length of a 2-D vector of length d plus isotropic Gaussian
// error with standard deviation sigma per axis (Rice mean).
inline float riceMean(float d,float sigma){
    if(!(sigma>0))return d;
    float ratio=d/sigma,q=.5f*ratio*ratio;
    if(q>=16){
        // Large noncentrality: expansion in the relative variance.
        float v=.5f/q;
        return d*(1+v*(.5f+v*(.125f+v*(.1875f+v*.5859375f))));
    }
    // A noncentral chi-square is a Poisson mixture of central laws.
    // Successive terms have ratio q*(k+1/2)/k^2 for k starting at 1.
    float term=1,sum=1;
    for(int k=1;k<=56;++k){
        term*=q*(k+.5f)/(k*k);
        sum+=term;
        if(term<sum*1.e-8f)break;
    }
    return sigma*1.2533141373f*(expf(-q)*sum);
}
struct EnergyScore {
    // All lengths are in map metres. The observed score predicts a
    // receiver reading. The raw score treats the same reading as exact.
    float raw=NAN,observed=NAN,spread=NAN,predictiveSpread=NAN;
    bool valid()const{return std::isfinite(raw) && std::isfinite(observed);}
};

// The offline recorder and live scorer use the same midpoint rule. Preserve
// station atoms on each route's own track table. The caller decides how to
// label an incomplete shortlist; its retained paths still have useful mass.
template<class Project,class Platforms,class Emit>
bool energyPoints(const PositionDensity& d,Project project,Platforms platforms,Emit emit,unsigned subdivisions=32,unsigned paths=PositionDensity::Limit){
    if(!(d.total>0) || !std::isfinite(d.total))return false;
    for(unsigned j=0;j<std::min(paths,d.n);++j){
        const auto& p=d.paths[j];
        for(int i=0;i<d.N;){
            float a=p.x[i],b=p.x[i+1];
            int end=i+1;
            if(a==b)while(end<d.N && p.x[end+1]==a)++end;
            float mass=(p.law.at(end)-p.law.at(i))*(p.mass/d.total);
            i=end;
            if(mass==0)continue;
            if(!(a<=b && mass>0 && mass<=1.00001f))return false;
            if(a==b){
                auto law=platforms(j,a);
                if(law.tracks.count()){
                    for(unsigned k=0;k<law.tracks.count();++k){
                        auto v=law.tracks.point(k);
                        // Splitting the smallest representable cell across
                        // platforms can round an individual point to zero.
                        // As for a zero cell above, keep the full log odds
                        // in the filter and omit only the zero cloud point.
                        float w=mass*law.probability(k);
                        if(w!=0 && !emit(j,v.east,v.north,w))return false;
                    }
                    continue;
                }
            }
            unsigned count=a==b?1:std::max(1u,unsigned(ceilf(subdivisions*mass)));
            for(unsigned k=0;k<count;++k){
                auto v=project(j,a+(b-a)*((k+.5f)/count));
                if(!emit(j,v.x,v.y,mass/count))return false;
            }
        }
    }
    return true;
}

template<unsigned Capacity>
class EnergyCloud {
    struct Point {float x,y,w;};
    Point points[Capacity];
    unsigned n=0;
    float sum=0;
public:
    bool add(float x,float y,float weight){
        if(!std::isfinite(x) || !std::isfinite(y) || !(weight>0) || !std::isfinite(weight) || n==Capacity)return false;
        points[n++]={x,y,weight};sum+=weight;return true;
    }
    unsigned size()const{return n;}
    template<class Generate> bool freezePoints(Generate generate){
        n=0;sum=0;
        bool ok=generate([&](unsigned,float x,float y,float w){return add(x,y,w);});
        if(!ok || !(fabsf(sum-1)<.0001f)){n=0;sum=0;return false;}
        return true;
    }
    template<class Project,class Platforms>
    bool freezeTracks(const PositionDensity& d,Project project,Platforms platforms,unsigned subdivisions=32){
        return freezePoints([&](auto emit){
            return !d.partial && subdivisions<=Capacity && energyPoints(d,project,platforms,emit,subdivisions);
        });
    }
    template<class Project>
    bool freeze(const PositionDensity& d,Project project,unsigned subdivisions=32){
        return freezeTracks(d,project,[&](unsigned,float a){return d.platforms(a);},subdivisions);
    }
    // Each call consumes a row of the triangular pair matrix. The
    // badge can resume in the next idle interval after handling touch.
    struct Sums {
        unsigned i=0;
        double loss=0,noisy=0,spread=0,predictive=0;
    };
    bool step(Sums& acc,float x,float y,float sigma,EnergyScore& out)const{
        if(acc.i>=n || !(sigma>=0) || !std::isfinite(sigma) || !std::isfinite(x) || !std::isfinite(y)){
            out={};return true;}
        // ES(P,y) = E|X-y| - E|X-X'|/2. For the receiver score,
        // convolve P with measurement error in BOTH expectations.
        // Independent errors in a pair have twice the variance. Even
        // a pair at the same quadrature node then contributes distance.
        auto a=points[acc.i];
        float e=hypotf(a.x-x,a.y-y);
        acc.loss+=a.w*e;acc.noisy+=a.w*riceMean(e,sigma);
        float pairSigma=1.4142135624f*sigma;
        float spread=0,predictive=a.w*a.w*(.88622692545f*sigma);
        for(unsigned j=0;j<acc.i;++j){
            auto b=points[j];float w=a.w*b.w,d=hypotf(a.x-b.x,a.y-b.y);
            spread+=w*d;predictive+=w*riceMean(d,pairSigma);
        }
        acc.spread+=spread;acc.predictive+=predictive;
        if(++acc.i<n)return false;
        acc.spread/=sum*sum;acc.predictive/=sum*sum;
        out={float(acc.loss/sum-acc.spread),float(acc.noisy/sum-acc.predictive),float(acc.spread),float(acc.predictive)};
        return true;
    }
    EnergyScore score(float x,float y,float sigma=0)const{
        Sums acc;EnergyScore out;
        while(!step(acc,x,y,sigma,out)){}
        return out;
    }
};
}
