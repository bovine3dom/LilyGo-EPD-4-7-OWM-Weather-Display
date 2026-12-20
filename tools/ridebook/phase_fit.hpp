// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>

namespace ridebook::pixel {
// GPS L1 C/A repeats every millisecond. Put each range residual on a
// circle with this circumference. A whole cycle changes neither coordinate.
// This gives a smooth likelihood even halfway between possible delays.
template<class T> class PhaseFit {
    static constexpr T radius=T(299792.458/6.283185307179586);
    T origin=0,weight=0,x=0,y=0,height=0,time=0;
    T cost=0,hh=0,ht=0,tt=0,xh=0,yh=0,xt=0,yt=0;
public:
    void add(T residual,T w,T h,T t){
        if(!(w>0))return;
        if(!weight){origin=residual;weight=w;x=radius;height=h;time=t;return;}
        T angle=(residual-origin)/radius;
        T dx=radius*std::cos(angle)-x,dy=radius*std::sin(angle)-y;
        T dh=h-height,dt=t-time;
        T a=w/(weight+w),b=weight*a;
        weight+=w;x+=a*dx;y+=a*dy;height+=a*dh;time+=a*dt;
        // The centred sum is the sum of squared pair chords, weighted by
        // wi*wj/sum(w). A common receiver clock only rotates the circle.
        cost+=b*(dx*dx+dy*dy);
        hh+=b*dh*dh;ht+=b*dh*dt;tt+=b*dt*dt;
        xh+=b*dx*dh;yh+=b*dy*dh;xt+=b*dx*dt;yt+=b*dy*dt;
    }
    T loss(T tail)const{
        // Linearise the chord along its tangent. Integrate two shared
        // Gaussian errors: receiver height and the coarse orbit time.
        // A poor phase match reduces the tangent projection smoothly.
        T ch=(x*yh-y*xh)/radius,ct=(x*yt-y*xt)/radius;
        T a=1+hh,b=std::max(T(0),tt-ht*ht/a),d=ct-ht*ch/a;
        T residual=std::max(T(0),cost-ch*ch/a-d*d/(1+b));
        return T(.5)*(std::log1p(hh)+std::log1p(b))+std::log1p(residual/tail);
    }
};
}
