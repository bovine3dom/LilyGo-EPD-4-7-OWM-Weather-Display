// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "tracker.hpp"
#include <cstring>

namespace field {
constexpr int Stride=Width/8, Plane=Stride*Height, HeadingSteps=64;
inline int headingFor(V direction){return int(std::lround(std::atan2(direction.y,direction.x)*(HeadingSteps/6.28318530718f)))&(HeadingSteps-1);}
// The canvas may already contain the probability layer. Save just the
// bytes under the marker, including the two partial edge bytes.
class Marker {
    static constexpr int R=16,RowBytes=(2*R+1+14)/8;
    uint8_t* canvas;
    uint8_t under[(2*R+1)*RowBytes];
    int ox=-100,oy=-100,oh=-2,os=-1,width,height;float dx=1,dy=0;
public:
    Marker(const uint8_t* b,uint8_t* c,int w=Width,int h=MapH):canvas(c),width(w),height(h) {
        if(b!=c)std::memcpy(c,b,Plane);
    }
    bool move(int x,int y,int heading,bool hollow) {
        if(x==ox && y==oy && heading==oh && hollow==os) return false;
        auto patch=[&](int cx,int cy,bool save){
            int left=std::max(0,cx-R)/8, end=(std::min(width,cx+R+1)+7)/8;
            if(end<=left)return;
            for(int j=std::max(0,cy-R);j<=std::min(height-1,cy+R);++j){
                auto row=canvas+j*Stride+left,copy=under+(j-cy+R)*RowBytes;
                if(save)std::memcpy(copy,row,end-left);
                else std::memcpy(row,copy,end-left);
            }
        };
        patch(ox,oy,false);
        patch(x,y,true);
        if(heading>=0 && oh!=heading){float angle=heading*(6.28318530718f/HeadingSteps);dx=std::cos(angle);dy=std::sin(angle);}
        ox=x;oy=y;oh=heading;os=hollow;
        for(int j=std::max(0,y-R);j<=std::min(height-1,y+R);++j)
            for(int i=std::max(0,x-R);i<=std::min(width-1,x+R);++i) {
                int a=i-x,b=j-y,d=a*a+b*b;
                float f=a*dx+b*dy,s=std::abs(-a*dy+b*dx);
                bool body;
                if(heading<0){if(d>90)continue;body=d<=42;}
                else{
                    if(f< -9 || f>16 || s>std::min(7.f,(16-f)*.64f))continue;
                    body=f>=-7 && f<=13 && s<=std::min(5.f,(13-f)*.60f);
                }
                bool ink=body && !(hollow && d<10);
                auto& v=canvas[j*Stride+i/8]; auto bit=uint8_t(128>>(i&7));
                if(ink) v|=bit; else v&=uint8_t(~bit);
            }
        return true;
    }
};
}
