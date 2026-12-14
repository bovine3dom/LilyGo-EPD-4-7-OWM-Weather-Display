// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "fast_atlas.h"
#include "station_name.h"
#include "world_zones.h"

namespace badge::card {
// The station table and its rank order fit in PSRAM while the keyboard is open.
// All key presses, paging and destination checks work with the SPI bus released.
class StationKeys {
    static constexpr unsigned Header=52;
    MapBuf<uint8_t> data,seen,reach;
    const uint8_t* rows=nullptr;
    NameIndex index;
    // One degree / 100 per strip. The three adjacent strips cover 350 m
    // even at the edge of a cell. Avoid a full scan for every onward call.
    static constexpr unsigned Strips=18001;
    MapBuf<uint16_t> strip,link,subset;
    MapBuf<uint32_t> offsets;
    const uint8_t* grid=nullptr;
    unsigned reachable=0;
    unsigned n=0,base[RideRefs::Tables+1]{};
    char bound[65]{};
    unsigned offset(unsigned k)const{return grid?sd::le32(grid+4*k):offsets.get()[k];}
    unsigned head(unsigned i)const{return grid?sd::le16(grid+6*n+2*i):strip.get()[i];}
    unsigned nextSite(unsigned j)const{return grid?sd::le16(grid+4*n+2*j):link.get()[j];}
    const uint8_t* row(unsigned k)const{return rows+offset(k);}
    static bool test(const MapBuf<uint8_t>& b,unsigned k){return b.get()[k/8]&(1<<(k%8));}
    static void set(const MapBuf<uint8_t>& b,unsigned k){b.get()[k/8]|=1<<(k%8);}
    bool decode(RideFiles f){
        auto& ref=f.refs->keyboard;
        if(ref.bytes<12 || ref.bytes>1024*1024)return false;
        Part baked=index.open(ref);
        unsigned length=unsigned(baked.len);rows=baked.p;
        if(!rows){
            MapBytes input;
            if(!f.open(f.ctx,0,ref,input) || input.len!=ref.bytes)return false;
            MapBuf<uint8_t> packed((uint8_t*)ps_malloc(ref.bytes));if(!packed)return false;
            for(unsigned at=0;at<ref.bytes;at+=57344)
                if(!input.get(at,packed.get()+at,std::min(57344u,ref.bytes-at)))return false;
            if(!f.verify((const char*)packed.get(),ref.bytes,ref.hash))return false;
            length=sd::le32(packed.get());
            if(length<Header || length>2*1024*1024)return false;
            data.reset((uint8_t*)ps_malloc(length));rows=data.get();
            if(!rows || tinfl_decompress_mem_to_mem(data.get(),length,packed.get()+4,ref.bytes-4,TINFL_FLAG_PARSE_ZLIB_HEADER)!=length)return false;
        }
        auto b=rows;
        if(length<Header || length>2*1024*1024 || memcmp(b,"RKB1",4) || !RideLookup::matches(b+4,f.refs->stops))return false;
        unsigned count=sd::le16(b+36),tables=sd::le16(b+38);
        if(!count || count==None || !tables || tables>RideRefs::Tables)return false;
        for(unsigned k=0;k<RideRefs::Tables;++k){
            unsigned len=sd::le16(b+40+2*k);
            if((k<tables)!=(len>0))return false;
            base[k+1]=base[k]+len;
        }
        if(base[RideRefs::Tables]!=count)return false;
        seen.reset((uint8_t*)ps_malloc((count+7)/8));
        reach.reset((uint8_t*)ps_calloc((count+7)/8,1));
        if(!seen || !reach)return false;
        // The build checks every row before it emits these immutable offsets.
        auto info=baked.p?quickLayer("KIX1",ref):Part{};
        if(info.p && info.len==6*count+2*Strips){
            grid=info.p;memcpy(bound,ref.hash,65);n=count;return true;
        }
        offsets.reset((uint32_t*)ps_calloc(count,sizeof(uint32_t)));
        strip.reset((uint16_t*)ps_malloc(Strips*sizeof(uint16_t)));
        link.reset((uint16_t*)ps_malloc(count*sizeof(uint16_t)));
        if(!offsets || !strip || !link)return false;
        std::fill_n(strip.get(),Strips,None);
        unsigned off=Header;
        for(unsigned k=0;k<count;++k){
            if(length-off<14)return false;
            auto p=b+off;unsigned id=sd::le16(p+8),group=sd::le16(p+10);
            int32_t y=val<int32_t>(p),x=val<int32_t>(p+4);
            auto end=(const uint8_t*)memchr(p+12,0,std::min(40u,length-off-12));
            if(id>=count || offsets.get()[id] || group>=count || !p[12] || !end ||
               y< -9000000 || y>9000000 || x< -18000000 || x>18000000)return false;
            auto& first=strip.get()[(y+9000000)/1000];
            link.get()[id]=first;first=id;
            offsets.get()[id]=off;off=unsigned(end+1-b);
        }
        if(off!=length)return false;
        memcpy(bound,ref.hash,65);n=count;return true;
    }
public:
    static constexpr uint16_t None=UINT16_MAX;
    bool boundTo(RideFiles f)const{return n && f.refs && !strcmp(bound,f.refs->keyboard.hash);}
    unsigned size()const{return n;}
    bool ready()const{return n!=0;}
    bool begin(RideFiles f){
        if(!f.refs || !f.verify || !f.open)return false;
        if(boundTo(f))return true;
        *this={};
        if(decode(f))return true;
        *this={};return false;
    }
    unsigned site(unsigned k,unsigned local)const{
        return k<RideRefs::Tables && local<base[k+1]-base[k]?base[k]+local:None;
    }
    int32_t lat(unsigned id)const{return id<n?val<int32_t>(row(id)):0;}
    int32_t lon(unsigned id)const{return id<n?val<int32_t>(row(id)+4):0;}
    const char* name(unsigned id)const{return id<n?(const char*)(row(id)+12):"?";}
    int zoneId(unsigned id,const WorldZones& zones)const{
        return id<n?zones.locate(lat(id)*.00001,lon(id)*.00001):-1;
    }
    uint32_t local(unsigned id,uint32_t utc,const WorldZones& zones)const{
        int off=zones.offset(zoneId(id,zones),utc);
        return (utc+(off==WorldZones::Unknown?0:60*off))%86400;
    }
    bool near(unsigned id,unsigned other)const{
        if(id>=n || other>=n)return false;
        if(id==other || sd::le16(row(id)+10)==sd::le16(row(other)+10))return true;
        float dy=(lat(id)-lat(other))*1.1132f;
        if(fabsf(dy)>350)return false;
        float dx=(lon(id)-lon(other))*1.1132f*cosf(lat(id)*1.74532925e-7f);
        return dx*dx+dy*dy<=350*350;
    }
    void clearReach(){subset.reset();reachable=0;if(n)memset(reach.get(),0,(n+7)/8);}
    void add(unsigned id){if(id<n && !test(reach,id)){subset.reset();set(reach,id);++reachable;}}
    // The operator of the selected train may omit the city, or spell it
    // differently from another operator at the same station. Expand just
    // the directly reachable sites. An alias cannot seed another alias.
    void aliases(){
        if(!n)return;
        memcpy(seen.get(),reach.get(),(n+7)/8);
        for(unsigned id=0;id<n;++id)if(test(seen,id) && (lat(id) || lon(id))){
            unsigned y=(lat(id)+9000000)/1000;
            for(unsigned k=y?y-1:0;k<=y+1 && k<Strips;++k)
                for(unsigned j=head(k);j!=None;j=nextSite(j))
                    if(!test(reach,j) && near(id,j))add(j);
        }
        // Keep the full set of possible destinations in directory order.
        // A one-letter query can then skip all unreachable stations.
        if(!reachable)return;
        subset.reset((uint16_t*)ps_malloc(reachable*sizeof(uint16_t)));
        if(subset){
            unsigned count=0;
            for(unsigned id=0;id<n;++id)if(test(reach,id))subset.get()[count++]=id;
            std::sort(subset.get(),subset.get()+count,[&](unsigned a,unsigned b){return offset(a)<offset(b);});
        }
    }
    template<size_t N> unsigned search(const char* query,bool onward,uint16_t (&out)[N])const{
        return search(query,onward,out,N);
    }
    unsigned search(const char* query,bool onward,uint16_t* out,unsigned limit)const{
        if(!n || !limit)return 0;
        Part candidates=index.candidates(query);
        if(candidates.p && (!query[1] || !query[2])){
            // The cached short lists contain the top 512 unfiltered answers.
            if(onward || limit>512)candidates={};
            else{
                unsigned count=std::min(limit,unsigned(candidates.len/2));
                for(unsigned j=0;j<count;++j)out[j]=sd::le16(candidates.p+2*j);
                return count;
            }
        }
        if(onward && subset && (!candidates.p || candidates.len>2*reachable))
            candidates={(const uint8_t*)subset.get(),2*reachable};
        memset(seen.get(),0,(n+7)/8);
        unsigned found=0,exact=0,prefix=0;
        auto next=rows+Header;
        unsigned total=candidates.p?unsigned(candidates.len/2):n;
        for(unsigned k=0;k<total;++k){
            const auto* p=next;
            if(candidates.p){
                unsigned id=sd::le16(candidates.p+2*k);
                if(id>=n)return 0;
                p=row(id);
            }else next+=13+strlen((const char*)(p+12));
            unsigned id=sd::le16(p+8),group=sd::le16(p+10);
            bool mapped=sd::le32(p) || sd::le32(p+4);
            const char* label=(const char*)(p+12);
            if(!mapped || (onward && !test(reach,id)) || test(seen,group))continue;
            unsigned quality=boarding::matchClass(label,query);if(!quality)continue;
            set(seen,group);
            unsigned pos=quality==3?exact:quality==2?prefix:found;
            if(pos>=limit)continue;
            if(found<limit)++found;
            memmove(out+pos+1,out+pos,(found-1-pos)*sizeof(*out));out[pos]=id;
            exact+=quality==3;prefix+=quality>=2;
            if(exact==limit || (!*query && found==limit))break;
        }
        return found;
    }
};
}
