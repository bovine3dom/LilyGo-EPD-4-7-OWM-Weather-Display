// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace ridebook {
// A platform is a discrete coordinate conditional on a station stop.
// The projected time and distance along the service remain unchanged.
struct CrossFix {float east=0,north=0,chain=0,sigma=0;};
struct PlatformTracks {
    struct Point {float east,north;};
    const uint8_t* p=nullptr;
    static float metres(const uint8_t* src){int32_t v;std::memcpy(&v,src,4);return float(v);}
    unsigned count()const{return p?p[4]:0;}
    float chain()const{return metres(p);}
    float nx()const{return int8_t(p[5])/127.f;}
    float ny()const{return int8_t(p[6])/127.f;}
    Point point(unsigned i)const{return {metres(p+7+8*i),metres(p+11+8*i)};}
};
struct TrackTable {
    const uint8_t* begin=nullptr;
    const uint8_t* end=nullptr;
    bool valid()const{
        for(auto p=begin;p!=end;){
            if(end-p<7 || p[4]<2 || p[4]>32 || end-p<7+8*p[4])return false;
            PlatformTracks t{p};float d=t.nx()*t.nx()+t.ny()*t.ny();
            if(d<.97f || d>1.03f)return false;
            p+=7+8*p[4];
        }
        return true;
    }
    template<class F> void each(F f)const{
        for(auto p=begin;p!=end;p+=7+8*p[4])f(PlatformTracks{p});
    }
    PlatformTracks at(float s)const{
        for(auto p=begin;p!=end;p+=7+8*p[4])if(PlatformTracks::metres(p)==s)return {p};
        return {};
    }
};
struct TrackLaw {
    PlatformTracks tracks;
    float offset=0,precision=0,total=0;
    TrackLaw(PlatformTracks t,CrossFix fix):tracks(t){
        // Use the raw cross-track residual once. A stationary sequence
        // shares GPS bias. The timetable's centreline is not a GPS fix.
        if(t.count() && fix.sigma>0 && fabsf(fix.chain-t.chain())<=315){
            auto a=t.point(0);
            offset=(fix.east-a.east)*t.nx()+(fix.north-a.north)*t.ny();
            precision=.5f/std::max(144.f,fix.sigma*fix.sigma);
        }
        for(unsigned i=0;i<t.count();++i)total+=weight(i);
    }
    float weight(unsigned i)const{
        if(!precision)return 1;
        auto a=tracks.point(0),b=tracks.point(i);
        float d=(b.east-a.east)*tracks.nx()+(b.north-a.north)*tracks.ny()-offset;
        return 1/(1+precision*d*d);
    }
    float probability(unsigned i)const{return weight(i)/total;}
    unsigned median()const{
        float left=total*.5f;
        for(unsigned i=0;i+1<tracks.count();++i){
            left-=weight(i);if(left<=0)return i;
        }
        return tracks.count()-1;
    }
};
}
