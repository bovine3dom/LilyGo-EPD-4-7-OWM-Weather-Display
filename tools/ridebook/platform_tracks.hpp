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
    static constexpr unsigned Stride=12;
    const uint8_t* p=nullptr;
    float shift=0;
    bool fractional=false;
    static float metres(const uint8_t* src){int32_t v;std::memcpy(&v,src,4);return float(v);}
    unsigned count()const{return p?p[4]:0;}
    float start()const{
        if(!fractional)return metres(p);
        float at;std::memcpy(&at,p,4);return at;
    }
    float chain()const{return start()+shift;}
    float nx()const{return int8_t(p[5])/127.f;}
    float ny()const{return int8_t(p[6])/127.f;}
    const uint8_t* extent(unsigned i)const{return p+7+Stride*i+8+(shift>0?2:0);}
    Point point(unsigned i)const{
        auto q=p+7+Stride*i;
        Point r{metres(q),metres(q+4)};
        if(!shift)return r;
        auto e=extent(i);
        float side=int8_t(e[1])*(fabsf(shift)/e[0]);
        return {r.east+shift*ny()+side*nx(),r.north-shift*nx()+side*ny()};
    }
    // A measurement may be partway down the platform. Keep every
    // alternative, and use only the common, ordered stretch of track.
    PlatformTracks along(float s)const{
        if(!p)return {};
        PlatformTracks t{p,s-start(),fractional};
        if(!t.shift)return t;
        Point previous{};
        for(unsigned i=0;i<count();++i){
            if(fabsf(t.shift)>*t.extent(i))return {};
            Point a=t.point(i);
            if(i && (a.east-previous.east)*nx()+(a.north-previous.north)*ny()<2)return {};
            previous=a;
        }
        return t;
    }
};
struct TrackTable {
    const uint8_t* begin=nullptr;
    const uint8_t* end=nullptr;
    // Resident SD windows start at any call, with fractional metre chords.
    bool fractional=false;
    static unsigned size(const uint8_t* p){return 7+PlatformTracks::Stride*p[4];}
    bool valid()const{
        for(auto p=begin;p!=end;){
            if(end-p<7 || p[4]<2 || p[4]>32 || end-p<size(p))return false;
            PlatformTracks t{p,0,fractional};if(!std::isfinite(t.start()))return false;
            float d=t.nx()*t.nx()+t.ny()*t.ny();
            if(d<.97f || d>1.03f)return false;
            p+=size(p);
        }
        return true;
    }
    template<class F> void each(F f)const{
        for(auto p=begin;p!=end;p+=size(p))f(PlatformTracks{p,0,fractional});
    }
    PlatformTracks at(float s)const{
        for(auto p=begin;p!=end;p+=size(p)){
            PlatformTracks t{p,0,fractional};if(t.start()==s)return t;
        }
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
