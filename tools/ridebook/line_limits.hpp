// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ridebook {
struct TrainRates {
    static constexpr float Power=.55f,Brake=.70f,MaxPower=1.f,MaxBrake=1.1f,Top=100.f;
};

// The abscissa always increases in the direction of travel. Squared
// speed is linear in distance at constant acceleration: dv²/dx = 2a.
struct SpeedStrip {
    struct Knot {float x,v2;};
    struct Span {float end;uint16_t forward,back;};
    static_assert(sizeof(Span)==8,"SPE1");
    const Knot* points=nullptr;
    unsigned count=0;
    static constexpr unsigned capacity(unsigned n){return 3*n+1;}
    // Compile one direction once, at book load. Use the tail of the
    // output buffer for the reverse pass. Each span consumes one bound
    // before it emits up to three knots.
    bool build(const uint8_t* raw,unsigned n,bool reverse,Knot* out){
        if(!n)return false;
        auto span=[&](unsigned i){
            Span s;std::memcpy(&s,raw+sizeof(Span)*(reverse?n-1-i:i),sizeof(s));return s;
        };
        auto x=[&](unsigned i){return reverse?(i==n?0.f:-span(i).end):(i?span(i-1).end:0.f);};
        auto cap=[&](unsigned i){
            auto s=span(i);unsigned k=reverse?s.back:s.forward;
            float v=k?std::min(TrainRates::Top,k/3.6f):TrainRates::Top;
            return k && (k<5 || k>450)?0.f:v*v;
        };
        auto bound=out+2*n;
        constexpr float a=2*TrainRates::Power,b=2*TrainRates::Brake;
        bound[n].v2=cap(n-1);
        for(unsigned i=n;i-->0;){
            float d=x(i+1)-x(i),limit=cap(i);
            if(!(d>0 && d<2000000 && limit>0))return false;
            bound[i].v2=std::min(limit,bound[i+1].v2+b*d);
        }
        points=out;count=0;
        float v=bound[0].v2;
        out[count++]={x(0),v};
        for(unsigned i=0;i<n;++i){
            float lo=x(i),hi=x(i+1),limit=cap(i);
            float w=std::min({bound[i+1].v2,limit,v+a*(hi-lo)});
            // Either cruise at the limit, or join the two ramps directly.
            float top=std::min(limit,(b*v+a*w+a*b*(hi-lo))/(a+b));
            float l=lo+(top-v)/a,r=hi-(top-w)/b;
            if(l>lo && l<hi)out[count++]={l,top};
            if(r>out[count-1].x && r<hi)out[count++]={r,top};
            out[count++]={hi,w};v=w;
        }
        return true;
    }
    unsigned interval(float x)const{
        unsigned l=0,h=count-1;
        while(h-l>1){unsigned m=(l+h)/2;if(points[m].x<=x)l=m;else h=m;}
        return l;
    }
    float squared(unsigned i,float x)const{
        auto a=points[i],b=points[i+1];
        return a.v2+(b.v2-a.v2)*std::clamp((x-a.x)/(b.x-a.x),0.f,1.f);
    }
    float speed(float x)const{return sqrtf(squared(interval(x),x));}
    bool binds(float from,float to,float v)const{
        unsigned i=interval(from);
        if(squared(i,from)<v*v)return true;
        while(i+2<count && points[i+1].x<to)if(points[++i].v2<v*v)return true;
        return squared(i,to)<v*v;
    }
};
struct LineLimits {
    SpeedStrip forward,back;
    const SpeedStrip* direction(int dir)const{return dir>0?&forward:&back;}
};
}
