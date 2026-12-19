// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include "leg_speed.hpp"
#include "../field_atlas/estimator_budget.hpp"

namespace ridebook {
// A bounded numerical distribution for progress on one directed rail path.
// Each cell carries probability, uniformly between its projected endpoints.
// Equal endpoints put the whole cell at a single position (a platform).
struct MotionLaw {
    // Subdivide each original interval linearly. This keeps the same
    // continuous prior when testing quadrature at higher resolution.
    static constexpr int Divide=rail_limits::divisions,Half=12*Divide,Cells=2*Half;
    static float knot(const float (&table)[13],int i){
        int n=std::abs(i-Half);
        if(n%Divide==0)return table[n/Divide];
        return table[n/Divide]+(table[n/Divide+1]-table[n/Divide])*(float(n%Divide)/Divide);
    }
    float cdf[Cells+1]{};
    static float z(int i){
        constexpr float knots[]={0,.2f,.4f,.6f,.8f,1,1.2f,1.5f,1.8f,2.2f,2.6f,3.2f,4};
        // Unit variance for the piecewise uniform reference law.
        return (i<Half?-1:1)*.99073613f*knot(knots,i);
    }
    static float normal(int i){
        constexpr float c[]={.5f,.57926473f,.65543159f,.72576118f,.78816285f,.84136637f,.88495471f,
                             .93322024f,.96409908f,.98612734f,.99537019f,.99934449f,1};
        float p=knot(c,i);return i<Half?1-p:p;
    }
    // The RF update changes each cell's mass. Convert its original
    // coordinate to a prior quantile before applying a bounded clock.
    static float percentile(float value){
        if(value<=z(0))return 0;
        if(value>=z(Cells))return 1;
        int a=0,b=Cells;
        while(b-a>1){int m=(a+b)/2;if(z(m)<=value)a=m;else b=m;}
        return normal(a)+(normal(b)-normal(a))*(value-z(a))/(z(b)-z(a));
    }
    float at(int i)const{return cdf[Cells]?cdf[i]:normal(i);}
    float mass(int i)const{return at(i+1)-at(i);}
    float quantile(float p)const{
        int i=0;while(i+1<Cells && (at(i+1)<p || !mass(i)))++i;
        return mass(i)>0?z(i)+(z(i+1)-z(i))*(p-at(i))/mass(i):z(i);
    }
    float median()const{return quantile(.5f);}
};

// A long sequence can put both ends of a cell at 1 in the display CDF.
// Keep the log likelihood separately so later evidence can revive it.
// Only the live filter needs this storage. The renderer takes a CDF copy.
struct MotionPosterior:MotionLaw {
    float logWeight[Cells]{},integral=1;
    // Prediction between turn observations during a controlled GPS gap.
    // Neighbouring motion ranks exchange mass. The pre-gap law is the
    // equilibrium, including any earlier evidence on this grid.
    bool diffuse(const MotionPosterior& prior,float step){
        if(!(step>0) || std::equal(logWeight,logWeight+Cells,prior.logWeight))return false;
        // Solve the implicit finite-volume step for y = mass / prior.
        // Each shared edge transfers g * (y[i] - y[i+1]) between cells.
        // Work from log mass: the visible CDF may have rounded to one.
        double right[Cells],y[Cells];
        auto weight=[&](int i){return (normal(i+1)-normal(i))*std::exp(double(prior.logWeight[i]));};
        auto width=[](int i){return z(i+1)-z(i);};
        double left=0,base=weight(0);
        for(int i=0;i<Cells;++i){
            double next=i+1<Cells?weight(i+1):0,g=0;
            if(next>0 && base>0){
                double a=width(i),b=width(i+1);
                g=4*step/((a+b)*(a/base+b/next));
            }
            double diag=base+g+left*(i?1-right[i-1]:0);
            if(!(diag>0))return false;
            double mass=(normal(i+1)-normal(i))*std::exp(double(logWeight[i]));
            y[i]=(mass+(i?left*y[i-1]:0))/diag;
            right[i]=g/diag;left=g;base=next;
        }
        float peak=-INFINITY;
        for(int i=Cells-1;i>=0;--i){
            if(i+1<Cells)y[i]+=right[i]*y[i+1];
            if(!(y[i]>0 && std::isfinite(y[i])))return false;
            peak=std::max(peak,prior.logWeight[i]+float(std::log(y[i])));
        }
        integral=0;
        for(int i=0;i<Cells;++i){
            logWeight[i]=prior.logWeight[i]+float(std::log(y[i]))-peak;
            integral+=(normal(i+1)-normal(i))*expf(logWeight[i]);
            cdf[i+1]=integral;
        }
        for(int i=1;i<=Cells;++i)cdf[i]/=integral;
        return true;
    }
    float condition(const float (&likelihood)[Cells]){
        bool equal=true;
        for(int i=1;i<Cells;++i)equal&=likelihood[i]==likelihood[0];
        if(equal)return likelihood[0];
        float peak=-INFINITY;
        for(int i=0;i<Cells;++i){
            logWeight[i]+=logf(likelihood[i]);
            peak=std::max(peak,logWeight[i]);
        }
        float sum=0;
        for(int i=0;i<Cells;++i){
            logWeight[i]-=peak;
            sum+=(normal(i+1)-normal(i))*expf(logWeight[i]);
            cdf[i+1]=sum;
        }
        for(int i=1;i<=Cells;++i)cdf[i]/=sum;
        float gain=expf(peak)*sum/integral;
        integral=sum;
        return gain;
    }
};

// Conditional errors about a moving rail trajectory, in metres and seconds.
// ds = v dt, dv = -v dt / Tau + sqrt(2/Tau) * cruiseSigma dW.
// Preserve the position/speed cross term from the receiver's Kalman update.
struct RailCovariance {
    float xx=0,xv=0,vv=1;
    static constexpr float Tau=45;
    // Correlation of the along-track error at this epoch with that
    // after a gap. Newly accumulated process noise is independent.
    float correlation(float gap,float cruiseSigma,float tau=Tau)const{
        if(!(gap>0))return 1;
        float variance=after(gap,cruiseSigma,tau).xx;
        if(!(xx>0 && variance>0))return 0;
        float shared=xx-tau*expm1f(-gap/tau)*xv;
        return std::clamp(shared/sqrtf(xx*variance),0.f,1.f);
    }
    RailCovariance after(float seconds,float cruiseSigma,float tau=Tau)const{
        if(!(seconds>0))return *this;
        float z=seconds/tau,u=-expm1f(-z),decay=1-u,travel=tau*u,variance=cruiseSigma*cruiseSigma;
        // The difference is O(z^3). Avoid cancellation on sub-second updates.
        float noise=z<.05f?z*z*z*(2.f/3-z*(.5f-z*7.f/30)):2*z-2*u-u*u;
        return {xx+2*travel*xv+travel*travel*vv+variance*tau*tau*noise,
                decay*(xv+travel*vv)+variance*tau*u*u,
                decay*decay*vv+variance*u*(2-u)};
    }
};

// Physical support of a directed path. At a reversal the ordered rail distance
// continues to increase even though the train changes its compass heading.
struct RailWindow {
    float low=-INFINITY,high=INFINITY;
    static RailWindow reachable(float chain,int dir,float seconds,float speed,float sigma,float speedSigma){
        constexpr float Power=LegSpeed::MaxPower,Brake=LegSpeed::MaxBrake,Top=LegSpeed::Top;
        bool measured=std::isfinite(speed) && speed>=0;
        float slow=measured?std::max(0.f,speed-4*speedSigma):0;
        float fast=measured?speed+4*speedSigma:Top;
        float cap=std::max(Top,fast);
        float brake=std::min(seconds,slow/Brake),power=std::min(seconds,(cap-fast)/Power);
        float near=slow*brake-.5f*Brake*brake*brake-4*sigma;
        float far=fast*power+.5f*Power*power*power+cap*(seconds-power)+4*sigma;
        return dir<0?RailWindow{chain-far,chain-near}:RailWindow{chain+near,chain+far};
    }
    float limit(float chain)const{return std::clamp(chain,low,high);}
};
}
