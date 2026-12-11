// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace field::tiles {
constexpr int Step=4096, X0=-18000000, Y0=-9000000, Cols=(36000000+Step-1)/Step, Rows=(18000000+Step-1)/Step;
constexpr unsigned Levels=4, KeyStride=100000000;
struct Box {int32_t w,s,e,n;};
struct Node {uint64_t id;int32_t x,y;}; // WGS84 longitude, latitude, E5
struct Edge {Node a,b;uint8_t flags;};
inline bool valid(Box b){return b.w>=-17900000 && b.e<=17900000 && b.s>=-8500000 && b.n<=8500000 && b.w<=b.e && b.s<=b.n;}
inline bool within(Box b,int x,int y){return x>=b.w && x<=b.e && y>=b.s && y<=b.n;}
inline int tx(int x){return (x-X0)/Step;} inline int ty(int y){return (y-Y0)/Step;}
inline uint32_t key(int x,int y){return uint32_t(y*Cols+x);}
inline Box tile(int x,int y,int factor=1){int w=X0+x*Step*factor,s=Y0+y*Step*factor;return {w,s,w+Step*factor,s+Step*factor};}
inline int factor(unsigned lv){return 2<<(2*lv);} // 2, 8, 32, 128 detail tiles per mask side
inline uint32_t maskKey(unsigned lv,int x,int y){return lv*KeyStride+key(x,y);}
inline int32_t s24(const uint8_t* b){uint32_t v=b[0]|uint32_t(b[1])<<8|uint32_t(b[2])<<16;return int32_t(v^0x800000)-0x800000;}
inline uint64_t id40(const uint8_t* b){return uint64_t(b[0])|(uint64_t(b[1])<<8)|(uint64_t(b[2])<<16)|(uint64_t(b[3])<<24)|(uint64_t(b[4])<<32);}
inline bool decode(const uint8_t* p,Box t,Edge& e){
    e={{id40(p),t.w+s24(p+10),t.s+s24(p+13)},{id40(p+5),t.w+s24(p+16),t.s+s24(p+19)},p[22]};
    return e.a.id && e.a.id<e.b.id && !p[23] && (e.flags&7)<=4 && !(e.flags&192) &&
        std::abs(e.a.x)<=18000000 && std::abs(e.b.x)<=18000000 && std::abs(e.a.y)<=9000000 && std::abs(e.b.y)<=9000000;
}
struct Slice {double first=0,last=1;};
inline bool cut(Box box,const Edge& e,Slice& t){
    t={};
    if(std::max(e.a.x,e.b.x)<box.w || std::min(e.a.x,e.b.x)>box.e || std::max(e.a.y,e.b.y)<box.s || std::min(e.a.y,e.b.y)>box.n)return false;
    if(within(box,e.a.x,e.a.y)&&within(box,e.b.x,e.b.y))return true;
    auto axis=[&](int a,int b,int lo,int hi){int d=b-a;if(!d)return a>=lo && a<=hi;
        double l=double(lo-a)/d,h=double(hi-a)/d;if(d<0)std::swap(l,h);
        t.first=std::max(t.first,l);t.last=std::min(t.last,h);return t.first<=t.last;};
    return axis(e.a.x,e.b.x,box.w,box.e) && axis(e.a.y,e.b.y,box.s,box.n);
}
// Select the one detail tile that owns a result in this closed query rectangle.
inline uint32_t owner(const Edge& e,Slice t,Box query){
    if(tx(e.a.x)==tx(e.b.x) && ty(e.a.y)==ty(e.b.y))return key(tx(e.a.x),ty(e.a.y));
    double m=(t.first+t.last)*.5;
    int x=int(std::floor(std::clamp(e.a.x+m*(e.b.x-e.a.x),double(query.w),double(query.e))));
    int y=int(std::floor(std::clamp(e.a.y+m*(e.b.y-e.a.y),double(query.s),double(query.n))));
    return key(tx(x),ty(y));
}
}
