// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
namespace badge::card {
struct ObjectRef {uint32_t bytes=0;char hash[65]{};};
struct RideRefs {
    static constexpr unsigned Tables=5;
    ObjectRef index{},stops{},keyboard{},sky{},times[Tables]{},curves[Tables]{},context[Tables]{},motion[Tables]{};
    ObjectRef* layer(const char* key){
        if(!strcmp(key,"ride-index"))return &index;
        if(!strcmp(key,"ride-stops"))return &stops;
        if(!strcmp(key,"ride-keyboard"))return &keyboard;
        if(!strcmp(key,"rail-sky"))return &sky;
        if(!strcmp(key,"europe-stations"))return times;
        if(!strcmp(key,"europe-curves"))return curves;
        if(!strcmp(key,"rail-context"))return context;
        if(!strcmp(key,"europe-motion"))return motion;
        constexpr const char* feeds[]={"great-britain-","irish-rail-","northern-ireland-","trenitalia-"};
        static_assert(sizeof(feeds)/sizeof(*feeds)==Tables-1);
        for(unsigned k=1;k<Tables;++k){
            size_t n=strlen(feeds[k-1]);if(strncmp(key,feeds[k-1],n))continue;
            if(!strcmp(key+n,"times"))return times+k;
            if(!strcmp(key+n,"curves"))return curves+k;
            if(!strcmp(key+n,"context"))return context+k;
            if(!strcmp(key+n,"motion"))return motion+k;
        }
        return nullptr;
    }
};
struct TerrainRef: ObjectRef {uint32_t gen=0;ObjectRef track{},regions{},scenery{};RideRefs ride{};char digest[65]{};};
// Read the canonical, sorted JSON emitted by field_atlas/card.py. The hash covers the exact edition bytes.
template<class Verify> bool terrainRef(const char* body,size_t n,Verify verify,TerrainRef& result){
    if(!body || !n || n>16384)return false;
    auto p=body,end=p+n;TerrainRef r;char prev[64]{};
    auto eat=[&](const char* s){auto k=strlen(s);if(k>size_t(end-p) || memcmp(p,s,k))return false;p+=k;return true;};
    auto number=[&](uint32_t& v,uint32_t max){v=0;if(p==end || *p<'1' || *p>'9')return false;
        do{unsigned d=*p++-'0';if(v>(max-d)/10)return false;v=10*v+d;}while(p!=end && *p>='0' && *p<='9');return true;};
    auto hash=[&](){if(end-p<64)return false;for(int i=0;i<64;++i)if(!(p[i]>='a' && p[i]<='f') && !(p[i]>='0' && p[i]<='9'))return false;p+=64;return true;};
    if(!eat("{\"edition\":"))return false;
    const char* start=p;if(!eat("{\"format\":1,\"generation\":") || !number(r.gen,0x7fffffffu) || !eat(",\"layers\":{"))return false;
    do{if(!eat("\""))return false;
        const char* name=p;while(p<end && ((*p>='a' && *p<='z') || (*p>='0' && *p<='9') || (p>name && (*p=='-' || *p=='_' || *p=='.'))))++p;
        char key[64]{};if(p==name || p-name>63)return false;memcpy(key,name,p-name);
        if(strcmp(prev,key)>=0)return false;
        strcpy(prev,key);uint32_t bytes;if(!eat("\":{\"bytes\":") || !number(bytes,1u<<30) || !eat(",\"sha256\":\""))return false;
        const char* h=p;if(!hash() || !eat("\"}"))return false;
        ObjectRef* layer=!strcmp(key,"europe-terrain")?static_cast<ObjectRef*>(&r):!strcmp(key,"europe-track")?&r.track:!strcmp(key,"field-detail-regions")?&r.regions:!strcmp(key,"europe-scenery")?&r.scenery:r.ride.layer(key);
        if(layer){memcpy(layer->hash,h,64);layer->bytes=bytes;}
    }while(eat(","));
    if(!eat("}}"))return false;
    size_t length=p-start;if(!eat(",\"sha256\":\""))return false;
    const char* h=p;if(!hash() || !eat("\"}\n") || p!=end || !r.bytes || !verify(start,length,h))return false;
    memcpy(r.digest,h,64);result=r;return true;
}
}
