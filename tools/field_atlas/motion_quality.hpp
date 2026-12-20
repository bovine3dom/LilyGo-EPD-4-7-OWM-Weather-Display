// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstdint>

namespace field {
// Android supplies one-dimensional 68% half-widths. Zero means absent on
// the wire; the first code represents a reported zero. See AssistPacket.
struct MotionQuality {
    uint8_t speed=0,bearing=0;
    static uint8_t encode(float x){
        if(!(x>=0 && std::isfinite(x)))return 0;
        return x>=252.015625f?255:uint8_t(1+ceil(16*sqrt(double(x))));
    }
    static float sigma(uint8_t code){
        int v=code?code-1:0;return v*v*(1.f/256);
    }
    bool present()const{return speed || bearing;}
};
struct MotionCalibration {
    float speedScale=1,angleScale=1;
    float variance(float floorMps,MotionQuality q)const{
        float reported=speedScale*MotionQuality::sigma(q.speed);
        return floorMps*floorMps+reported*reported;
    }
    // Precision of a speed contrast relative to its intrinsic scale.
    // 40 ± 5 m/s still strongly separates a train from a walk. At
    // 1 ± 5 m/s the same measurement is much less informative.
    float confidence(float v,float scale,MotionQuality q)const{
        if(!q.speed)return 1;
        float contrast=v*v+scale*scale;
        return contrast/(contrast+variance(0,q));
    }
    // Average a cosine over a wrapped normal bearing. Axis alignment
    // uses cos²(theta), hence harmonic 2. Directed motion uses 1.
    float alignment(MotionQuality q,int harmonic=1)const{
        if(!q.bearing)return 1;
        float a=angleScale*harmonic*.01745329252f*MotionQuality::sigma(q.bearing);
        return expf(-.5f*a*a);
    }
};
}
