// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "phone_orbits.hpp"

namespace ridebook::pixel {
// Evaluate one simultaneous group at many nearby points. Keep satellite
// positions, signal flight times and the common range subtraction in double.
// The S3 has a hardware FPU for float. Use it for small local differences.
class LocalCodes {
    struct V {
        float x,y,z;
        static V local(XYZ a){return {float(a.x),float(a.y),float(a.z)};}
        V operator+(V b)const{return {x+b.x,y+b.y,z+b.z};}
        V operator-(V b)const{return {x-b.x,y-b.y,z-b.z};}
        V operator*(float f)const{return {x*f,y*f,z*f};}
        float dot(V b)const{return x*b.x+y*b.y+z*b.z;}
    };
    struct Signal {
        V ray,gradient,velocity;
        float code,rate,weight,precision,inverse;
    } signals[Epoch::Limit];
    const RangePanel& panel;
    V east,north,ee,en,nn,up;
    float inverseRadius;
    // Second-order expansion of ECEF in longitude and latitude (radians).
    V offset(float a,float b)const{return (east+ee*a+en*b)*a+(north+nn*b)*b;}
public:
    explicit LocalCodes(const RangePanel& p):panel(p){}
    // Re-centre at every change of epoch, reference height or patch.
    void centre(double lat,double lon,double h){
        const auto origin=ecef(lat,lon,h);
        double a=lon*(Pi/180),b=lat*(Pi/180),s=sin(b),c=cos(b),ca=cos(a),sa=sin(a);
        constexpr double e2=.0066943799901413165;
        double w=1-e2*s*s,n=6378137/sqrt(w),m=n*(1-e2)/w;
        auto e=XYZ{-sa,ca,0},q=XYZ{-s*ca,-s*sa,c},u=XYZ{c*ca,c*sa,s};
        east=V::local(e*((n+h)*c));north=V::local(q*(m+h));
        ee=V::local(XYZ{ca,sa,0}*(-.5*(n+h)*c));
        en=V::local(e*(-s*(m+h)));
        nn=V::local(q*(1.5*m*e2*s*c/w)-u*(.5*(m+h)));
        inverseRadius=1/origin.norm();up=V::local(origin*inverseRadius);
        double common=0;
        for(unsigned i=0;i<panel.n;++i){
            auto& o=panel.obs[i];auto& r=signals[i];
            double d=geometric(origin,o.xyz),angle=Omega*d/C;
            double residual=panel.range(i)-d;
            if(!i)common=residual;
            r.code=float(i<panel.timed?residual-common:std::remainder(residual-common,C*.001));
            r.inverse=1/d;r.weight=o.precision;
            auto ray=(o.xyz-origin)*(1/d);
            r.ray=V::local(ray);r.velocity=V::local(o.velocity);
            r.precision=o.ratePrecision;r.rate=o.rate-ray.dot(o.velocity);
            // Differentiate the same Earth rotation as geometric().
            auto sv=o.xyz;
            XYZ change{sv.y-angle*sv.x,-sv.x-angle*sv.y,0};
            XYZ rotated{sv.x+angle*(sv.y-.5*angle*sv.x),sv.y-angle*(sv.x+.5*angle*sv.y),sv.z};
            auto at=(rotated-origin)*(1/d);
            r.gradient=V::local(at*(1/(1-at.dot(change)*(Omega/C))));
        }
    }
    float cost(float a,float b,float da,float db,float speed,float sigma,float height)const{
        auto x=offset(a,b),delta=offset(a+da,b+db)-x;
        auto tangent=delta*(1/std::max(.1f,sqrtf(delta.dot(delta))));
        auto vertical=(up+(x-up*up.dot(x))*inverseRadius)*height;
        auto square=x.dot(x);
        RangePanel::Codes<float> code;
        RangePanel::Fit<float> drift;
        for(unsigned i=0;i<panel.n;++i){
            auto& r=signals[i];
            float along=r.gradient.dot(x);
            float residual=r.code+along-.5f*(square-along*along)*r.inverse;
            auto change=(r.ray*along-x)*r.inverse,ray=r.ray+change;
            if(i<panel.timed)code.full.add(residual,r.weight,ray.dot(vertical));
            else{
                auto& o=panel.obs[i];
                code.addPhase(residual,r.weight,ray.dot(vertical),(ray.dot(r.velocity)-o.drift)*o.seconds,i==panel.timed);
            }
            if(r.precision>0){
                float slope=ray.dot(tangent);
                drift.add(r.rate-change.dot(r.velocity)+slope*speed,r.precision,slope*sigma);
            }
        }
        auto& noise=panel.noise;
        return code.loss(noise,panel.n>panel.timed)+noise.ratePower*drift.loss(noise.tail);
    }
};
}
