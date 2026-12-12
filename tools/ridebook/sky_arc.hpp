// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cmath>
#include <cstdint>

namespace ridebook::sky {
// Coarse GPS sky directions only. Units: mean GPS orbit radius, radians internally, elapsed seconds.
// A time origin shared by successive observations suffices. Reset the cache with the badge tick.
constexpr float Rad=.01745329252f, Spin=7.2921151467e-5f, Rate=.00014585684f;
struct Vec {
    float x=0,y=0,z=0;
    Vec operator*(float s)const{return {x*s,y*s,z*s};}
    Vec operator+(Vec b)const{return {x+b.x,y+b.y,z+b.z};}
    float dot(Vec b)const{return x*b.x+y*b.y+z*b.z;}
    Vec cross(Vec b)const{return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    float length()const{return sqrtf(dot(*this));}
    Vec rotate(float a)const{
        float c=cosf(a),s=sinf(a);return {x*c-y*s,x*s+y*c,z};
    }
};
enum class Exposure {Unknown,Clear,Blocked};
struct Bearing {
    float az=0,el=0,guard=0;
    int radius()const{
        float width=el+guard>=90?180.f:asinf(fminf(1.f,sinf(guard*Rad)/cosf(el*Rad)))/Rad;
        return int(ceilf(width/5))+1;
    }
    // Keep a 5 degree terrain margin in addition to the age allowance. Check the whole azimuth cone.
    Exposure exposure(const uint8_t (&skyline)[72])const{
        if(!(az>=0 && az<=360 && el>0 && el<=90 && guard>=0 && guard<=10))return Exposure::Unknown;
        int n=radius(),k=int(lroundf(az/5));
        unsigned lo=90,hi=0;
        for(int i=k-n;i<=k+n;++i){
            unsigned h=skyline[(i+72)%72];
            if(h>90)return Exposure::Unknown;
            if(h<lo)lo=h;
            if(h>hi)hi=h;
        }
        if(el>hi+5.f+guard)return Exposure::Clear;
        if(el+5.f+guard<lo)return Exposure::Blocked;
        return Exposure::Unknown;
    }
};
struct Site {
    Vec east,north,up,origin;
    bool valid=false;
    Site(float lon,float lat){
        if(!(fabsf(lat)<=90 && fabsf(lon)<=180))return;
        east={-sinf(lon*Rad),cosf(lon*Rad),0};
        up={cosf(lat*Rad)*east.y,-cosf(lat*Rad)*east.x,sinf(lat*Rad)};
        north=up.cross(east);
        constexpr float E2=.00669438f;
        origin=up*(6378137.f/26560000.f/sqrtf(1-E2*up.z*up.z));origin.z*=1-E2;
        valid=true;
    }
    Vec point(unsigned az,unsigned el)const{
        Vec dir=(east*sinf(az*Rad)+north*cosf(az*Rad))*cosf(el*Rad)+up*sinf(el*Rad);
        float a=dir.dot(origin);
        return origin+dir*(sqrtf(1-origin.dot(origin)+a*a)-a);
    }
    Bearing bearing(Vec satellite)const{
        Vec delta=satellite+origin*(-1);
        float e=delta.dot(east),n=delta.dot(north),a=atan2f(e,n)/Rad;
        return {a<0?a+360:a,atan2f(delta.dot(up),sqrtf(e*e+n*n))/Rad};
    }
};

// A fresh pair defines a local circular orbit. Reject frozen directions and unlikely plane or speed.
// Keep the last accepted pair until expiry if one later observation disagrees.
class Arc {
    Vec seed,last,tangent;
    uint32_t first=0,epoch=0;
    bool pending=false,ready=false;
public:
    static constexpr unsigned MinGap=720, MaxGap=2100, Life=7200;
    bool observe(uint32_t t,const Site& site,unsigned az,unsigned el,unsigned flags){
        unsigned orbit=flags&0xd0;
        if(!site.valid || az>360 || !el || el>90 || (orbit!=0x40 && orbit!=0xc0))return false;
        if((pending && t<=first) || (ready && t<=epoch))return false;
        Vec now=site.point(az,el);
        if(!pending || t-first>MaxGap){seed=now;first=t;pending=true;return false;}
        auto dt=t-first;
        if(dt<MinGap)return false;
        Vec a=seed.rotate(-Spin*dt),plane=a.cross(now);
        seed=now;first=t;
        float norm=plane.length(),expected=sinf(Rate*dt);
        if(norm<.78f*expected || norm>1.22f*expected || a.dot(now)<0)return false;
        // GPS inclination is about 55 degrees. Allow for whole-degree angle quantisation.
        float cosInclination=plane.z/norm;
        if(cosInclination<.39f || cosInclination>.75f)return false;
        tangent=plane.cross(now)*(1/norm);last=now;epoch=t;ready=true;
        return true;
    }
    bool predict(uint32_t t,const Site& site,Bearing& out)const{
        if(!ready || !site.valid || t<epoch || t-epoch>Life)return false;
        float dt=t-epoch;
        Vec inertial=last*cosf(Rate*dt)+tangent*sinf(Rate*dt);
        out=site.bearing(inertial.rotate(-Spin*dt));
        out.guard=dt<=900?2:dt<=1800?3:dt<=3600?5:10;
        return true;
    }
};

class Sky {
    Arc gps[32];
public:
    void clear(){for(auto& arc:gps)arc=Arc{};}
    bool observe(unsigned sv,uint32_t t,const Site& site,unsigned az,unsigned el,unsigned flags){
        return sv>=1 && sv<=32 && gps[sv-1].observe(t,site,az,el,flags);
    }
    bool predict(unsigned sv,uint32_t t,const Site& site,Bearing& out)const{
        return sv>=1 && sv<=32 && gps[sv-1].predict(t,site,out);
    }
};
static_assert(sizeof(Sky)<=2048);
} // namespace ridebook::sky
