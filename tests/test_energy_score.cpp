// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/energy_score.hpp"
#include <cassert>
#include <iostream>

using namespace ridebook;
struct V {float x,y;};
static V rail(unsigned,float s){return {s,0};}
static bool close(float a,float b,float tol=.0001f){return std::abs(a-b)<tol;}

static void noise(){
    for(int i=0;i<2000;++i){
        double d=i*.01,q=d*d/2;
        double exact=std::sqrt(1.5707963267948966)*std::exp(-q/2)*
            ((1+q)*std::cyl_bessel_i(0,q/2)+q*std::cyl_bessel_i(1,q/2));
        assert(std::abs(riceMean(3*d,3)/3-exact)<.000003*exact);
    }
    PositionDensity d;d.add({},3,0,1,false);
    EnergyCloud<64> cloud;assert(cloud.freeze(d,rail) && cloud.size()==1);
    auto s=cloud.score(0,4);assert(s.raw==5 && s.observed==5 && s.spread==0);
    s=cloud.score(3,0,10);
    assert(close(s.observed,10*(1.2533141373-.88622692545)) && close(s.predictiveSpread,8.86226925));
    assert(!cloud.score(NAN,0).valid() && !cloud.score(0,0,-1).valid());
}
static void branches(){
    // Two tracks 100 metres apart. The best forecast over three
    // returns on A and one on B assigns exactly 75% to A.
    float best=1.e6f;int winner=0;
    for(int k=0;k<=100;++k){
        PositionDensity d;d.add({0,0},0,0,k,false);d.add({1,0},0,0,100-k,false);
        EnergyCloud<64> cloud;
        assert(cloud.freeze(d,[&](unsigned j,float){return d.paths[j].key.run?V{60,80}:V{0,0};}));
        auto a=cloud.score(0,0),b=cloud.score(60,80);
        assert(close(a.raw,(100-k)*(100-k)/100.f) && close(b.raw,k*k/100.f));
        float avg=(3*a.raw+b.raw)/4;
        if(avg<best){best=avg;winner=k;}
    }
    assert(winner==75 && close(best,18.75f));
}
static void stationary(){
    uint8_t bytes[31]={};
    auto put=[&](unsigned i,int32_t x){std::memcpy(bytes+i,&x,4);};
    put(0,100);bytes[4]=2;bytes[6]=127;put(7,22);put(11,10);put(19,22);put(23,40);
    PositionDensity d;d.add({},100,0,1,true);d.tracks={bytes,bytes+31};
    EnergyCloud<64> cloud;assert(cloud.freeze(d,rail) && cloud.size()==2);
    auto a=cloud.score(22,10);assert(close(a.spread,7.5f) && close(a.raw,7.5f));
    // The tiny alternative is positive, but its two platform atoms
    // round to zero. The forecast on the main branch stays scoreable.
    d.add({1,1},100,0,std::numeric_limits<float>::denorm_min(),true);
    assert(d.n==2 && d.paths[1].mass>0 && cloud.freeze(d,rail));
    assert(cloud.size()==2 && close(cloud.score(22,10).raw,a.raw));
    d.crossFix={22,40,100,5};assert(cloud.freeze(d,rail));
    auto b=cloud.score(22,40,3);assert(b.raw<2 && b.observed>0);
    // A previous forecast must never survive a failed projection.
    d.partial=true;assert(!cloud.freeze(d,rail) && !cloud.score(22,40).valid());
    d.partial=false;EnergyCloud<1> tiny;assert(!tiny.freeze(d,rail,1) && !tiny.score(0,0).valid());
}
static void continuous(){
    float f[25],r[25];MotionLaw law,rev;
    for(int j=0;j<=24;++j){
        f[j]=j*10;r[24-j]=f[j];law.cdf[j]=j/24.f;rev.cdf[24-j]=1-law.cdf[j];
    }
    PositionDensity d;d.project({},f,law,1,1,false,false);
    EnergyCloud<512> cloud;assert(cloud.freeze(d,rail,432));
    auto a=cloud.score(120,0);
    // Uniform [0,240]: the energy score reduces to CRPS on this straight.
    assert(close(a.raw,20,.002f) && close(a.spread,40,.002f));
    d.clear();d.project({},r,rev,1,-1,false,false);
    assert(cloud.freeze(d,rail,432));assert(close(cloud.score(120,0).raw,a.raw,.002f));
    assert(cloud.freeze(d,[](unsigned,float s){return V{fabsf(s-120),0};},432));
    assert(close(cloud.score(0,0).raw,40,.002f)); // double back through the same map points
    d.clear();assert(!cloud.freeze(d,rail));
}
int main(){
    noise();branches();stationary();continuous();
    std::cout<<"2-D energy: noise convolution, branch calibration, platforms, reversal and continuous cells passed.\n";
}
