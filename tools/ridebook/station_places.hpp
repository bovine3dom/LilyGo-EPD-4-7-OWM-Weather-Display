// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_record.hpp"
#include "station_gate.hpp"
#include <cmath>

namespace ridebook {
struct PlaceHit { uint32_t id=0; int metres=-1; bool ambiguous=false; };

// A read-only view over the field atlas. Coordinates use the map's metric grid. No heap or active line.
class StationPlaces {
    static constexpr unsigned Row=14, Alias=8;
    const uint8_t* rows=nullptr;
    unsigned n=0, aliases=0;
    static uint32_t word(const uint8_t* p){
        return uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24;
    }
    static unsigned half(const uint8_t* p){return p[0] | unsigned(p[1])<<8;}
    const uint8_t* at(unsigned i)const{return rows+Row*i;}
public:
    bool begin(const uint8_t* b,size_t len){
        *this={};
        if(!b || len<12 || std::memcmp(b,"PLS1",4))return false;
        unsigned count=half(b+4),links=half(b+6);
        if(!count || len!=12+Row*count+Alias*links || record_crc(b+12,len-12)!=word(b+8))return false;
        auto p=b+12;
        for(unsigned i=0;i<count;++i,p+=Row)
            if(!word(p+8) || half(p+12)>400 || half(p+12)<50 ||
               (i && int32_t(word(p))<int32_t(word(p-Row))))return false;
        for(unsigned i=0;i<links;++i,p+=Alias)
            if(!word(p) || !word(p+4) || (i && word(p)<=word(p-Alias)))return false;
        rows=b+12;n=count;aliases=links;return true;
    }
    unsigned points()const{return n;}
    uint32_t checksum()const{return rows?word(rows-4):0;}
    Anchor point(unsigned i)const{
        if(i>=n)return {};
        auto p=at(i);return {word(p+8),0,float(int32_t(word(p))),float(int32_t(word(p+4)))};
    }
    uint32_t canonical(uint32_t id)const{
        if(!aliases)return id;
        auto a=at(n);unsigned l=0,h=aliases;
        while(l<h){unsigned m=(l+h)/2;if(word(a+Alias*m)<id)l=m+1;else h=m;}
        return l<aliases && word(a+Alias*l)==id?word(a+Alias*l+4):id;
    }
    PlaceHit locate(float east,float north,float sigma,uint32_t held=0)const{
        if(!n || !std::isfinite(east) || !std::isfinite(north) || !(sigma>=0 && std::isfinite(sigma)))return {};
        constexpr float Reach=490;  // 400 m radius, 35 m position error and 45 m to retain a held place
        unsigned l=0,h=n;
        while(l<h){unsigned m=(l+h)/2;if(int32_t(word(at(m)))<east-Reach)l=m+1;else h=m;}
        float best=INFINITY,other=INFINITY;uint32_t id=0;
        for(unsigned i=l;i<n;++i){
            auto p=at(i);float dx=float(int32_t(word(p)))-east;if(dx>Reach)break;
            float dy=float(int32_t(word(p+4)))-north,d=dx*dx+dy*dy;
            auto place=word(p+8);
            float radius=half(p+12)+std::min(sigma,35.f)+(place==held?45:0);
            if(d+2*sigma*sigma>radius*radius)continue;
            if(place==id){best=std::min(best,d);continue;}
            if(d<best){other=best;best=d;id=place;}else other=std::min(other,d);
        }
        if(!id)return {};
        float dist=std::sqrt(best),margin=std::max(45.f,2*sigma);
        bool unclear=other<(dist+margin)*(dist+margin);
        return {unclear?0u:id,int(std::lround(dist)),unclear};
    }
};
}
