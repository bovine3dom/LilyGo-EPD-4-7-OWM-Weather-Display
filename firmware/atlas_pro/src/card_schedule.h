// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_edition.h"
#include "../../../tools/field_atlas/estimator_budget.hpp"
#include "route_audit.h"
#include "elevation.h"
#include "../../../tools/ridebook/run_plan.hpp"
#include "../../../tools/ridebook/route_weight.hpp"
#include "../../../tools/ridebook/station_ride.hpp"

namespace badge::card {
namespace sd=ridebook::sd;
// Each context lasts for one read-only SPI session. Results hold values, never FIL pointers.
struct RideFiles {
    const RideRefs* refs=nullptr;
    void* ctx=nullptr;
    bool (*open)(void*,unsigned,const ObjectRef&,MapBytes&)=nullptr;
    bool (*verify)(const char*,size_t,const char*)=nullptr;
    const bool* stopped=nullptr;
    bool interrupted()const{return stopped && *stopped;}
};
struct NearbyStop {char name[32]{};};
struct StopName {
    int32_t lat=0,lon=0;
    char name[40]{};
    int64_t utc=0;
    bool approximate=false;
    bool mapped()const{return lat || lon;}
};
struct CardTrain {
    sd::Match match{};sd::Run run{};int64_t departure=0,nextDeparture=0;
    StopName from,to,here,next;
    char label[32]{};
    bool approximate=false,presence=false,moving=false;
    uint8_t source=0;
    // Run ordinals are file-local. Even at minimum row size a 1 GiB
    // object cannot have 2^26 separate two-call runs.
    ridebook::RunKey key()const{
        return {int((uint32_t(source)<<26)|match.at.key.run),uint32_t(match.at.key.day)};
    }
    int16_t estimate()const{return presence?INT16_MIN:minutes();}
    bool usual()const{return match.at.basis==sd::Basis::Usual;}
    int minutes()const{int s=match.at.delta;return (s+(s<0?-30:30))/60;}
};
struct TrainPage {
    static constexpr unsigned Limit=sd::Answer::Keep;
    CardTrain trains[Limit];
    unsigned n=0,total=0,skipped=0,table=0;
    sd::Status status=sd::Status::NoStation;
    bool more()const{return n+skipped<total;}

    // Share route windows while keeping feed keys, picker order and
    // search weights intact. Two feeds can publish
    // different arrival times for the same public departure.
    static bool sharedWindow(const CardTrain& a,const CardTrain& b){
        return a.moving && a.label[0] && a.departure && a.next.utc &&
            b.moving && b.source!=a.source && b.run.count==a.run.count &&
            b.match.at.seq==a.match.at.seq && b.departure==a.departure &&
            b.from.utc==a.from.utc && b.to.utc==a.to.utc &&
            !strcmp(b.label,a.label) && !strcmp(b.from.name,a.from.name) &&
            !strcmp(b.to.name,a.to.name) && !strcmp(b.here.name,a.here.name) &&
            !strcmp(b.next.name,a.next.name);
    }
    ridebook::RouteWeight::Features pairFeatures(const sd::ReceiverEpoch& fix,unsigned second)const{
        using Gate=ridebook::RouteWeight;
        const auto& a=trains[0];auto& b=trains[second];
        int32_t gap=INT16_MAX;
        for(unsigned j=second+1;j<n;++j){
            if(sharedWindow(a,trains[j]) || sharedWindow(b,trains[j]))continue;
            gap=trains[j].match.score-a.match.score;break;
        }
        // Zero forecast age: one likelihood at launch, across all horizons.
        return {{0,Gate::feature(lroundf(fix.kmh*10/3.6f)),Gate::feature(lroundf(fix.sigmaM)),
                 Gate::feature(a.match.at.delta),Gate::feature(b.match.score-a.match.score),Gate::feature(gap),
                 Gate::feature(total),Gate::feature(a.next.utc-a.departure),
                 Gate::feature(a.next.utc+a.match.at.delta-fix.utc)}};
    }
    // Effective count among the first six distinct proposals. Compute
    // before geometry reads. The journal keeps this plan at every budget.
    unsigned requestWidth(uint16_t* members=nullptr,uint8_t* sharedWith=nullptr)const{
        static_assert(Limit<=16);
        constexpr unsigned maxRows=rail_limits::services;
        unsigned rows[maxRows],kept=0;float sum=0,square=0;
        for(unsigned j=0;j<n && (kept<maxRows || sharedWith);++j){
            // A second publisher can describe the same departure with
            // different call times. Keep the key and its representative.
            unsigned k=0;
            while(k<kept && !sharedWindow(trains[rows[k]],trains[j]))++k;
            if(sharedWith)sharedWith[j]=k<kept?rows[k]+1:0;
            if(k<kept || kept==maxRows)continue;
            rows[kept++]=j;
            float w=expf((float(trains[0].match.score)-trains[j].match.score)/600);
            sum+=w;square+=w*w;
        }
        unsigned width=kept<=2 || maxRows>6?kept:std::clamp(unsigned(ceilf(sum*sum/square)),2u,kept);
        if(members){
            *members=0;
            for(unsigned k=0;k<width;++k)*members|=uint16_t(1u<<rows[k]);
        }
        return width;
    }
    unsigned secondWindow()const{
        if(n>=3)for(unsigned j=1;j<n;++j)if(!sharedWindow(trains[0],trains[j]))return j;
        return 1;
    }
};

// One search workspace, independent of the number of trains on the card. Allocate it in PSRAM.
class RideLookup {
    static constexpr unsigned Capacity=85,Page=4096;
    RideFiles files;
    MapBytes stops,times;
    alignas(4) uint8_t directory[1024],block[Page];
    unsigned tables=0;
    unsigned loaded=UINT32_MAX,table=UINT32_MAX,headerCrc=0;
    sd::StationCard card;
    sd::StationSearch search;
    sd::StationCard::Area area;
    sd::Answer answer;
    const uint8_t* entry(unsigned k)const{return directory+48+96*k;}
public:
    static bool matches(const uint8_t* digest,const ObjectRef& ref){
        constexpr char hex[]="0123456789abcdef";
        for(int i=0;i<32;++i)if(hex[digest[i]>>4]!=ref.hash[2*i] || hex[digest[i]&15]!=ref.hash[2*i+1])return false;
        return true;
    }
private:
    bool covers(unsigned k,const sd::Observation& o)const{
        auto r=entry(k);return o.lon>=val<int32_t>(r+76) && o.lat>=val<int32_t>(r+80) &&
            o.lon<=val<int32_t>(r+84) && o.lat<=val<int32_t>(r+88);
    }
    bool select(unsigned k){
        if(table==k)return true;
        table=UINT32_MAX;
        const auto& ref=files.refs->times[k];auto r=entry(k);
        if(!files.open(files.ctx,1,ref,times) || times.len!=ref.bytes)return false;
        headerCrc=sd::le32(r+92);
        uint8_t edition[32];memcpy(edition,r+32,32);
        if(!card.open(*this,times.len,edition))return false;
        table=k;return true;
    }
    bool stop(const sd::Call& c,int64_t stamp,StopName& out){
        auto r=entry(table);unsigned count=sd::le32(r+72);
        if(c.site>=count)return false;
        unsigned start=c.site/Capacity,pg=sd::le32(r+68)+start;
        if(loaded!=pg){
            loaded=UINT32_MAX;
            if(!stops.get(pg*Page,block,Page) || memcmp(block,"RDS1",4) || sd::le32(block+4)!=pg ||
               sd::le16(block+8)!=table || sd::le16(block+10)!=std::min(Capacity,count-start*Capacity) ||
               sd::crc32(block,Page-4,sd::le32(r+92))!=sd::le32(block+Page-4))return false;
            loaded=pg;
        }
        auto p=block+12+48*(c.site%Capacity);out.lat=val<int32_t>(p);out.lon=val<int32_t>(p+4);
        if(out.lat< -9000000 || out.lat>9000000 || out.lon< -18000000 || out.lon>18000000 || !p[8] || p[47])return false;
        memcpy(out.name,p+8,sizeof(out.name));out.utc=stamp;out.approximate=c.flags&16;return true;
    }
    static void trainName(const char* in,char (&out)[32]){
        // The stop dictionary already has panel glyphs. Convert the short UTF-8 service label here.
        unsigned n=0;
        while(*in && n+1<sizeof(out)){
            unsigned c=uint8_t(*in++);
            if(c==0xc3 && (uint8_t(*in)&0xc0)==0x80)c=uint8_t(*in++)+64;
            else if(c>=128){while((uint8_t(*in)&0xc0)==0x80)++in;c='?';}
            out[n++]=char(c);
        }
        out[n]=0;
    }
    bool detail(sd::Match m,sd::Event event,CardTrain& out){
        out={};out.match=m;out.source=table;out.presence=event==sd::Event::Present;auto key=m.at.key;int64_t zero=card.dayZero(key.day);
        sd::Run run;sd::Call c;char name[96];
        if(!card.run(*this,key.run,run) || !card.call(*this,run,m.at.seq,c) || c.flags>=16 || c.flags==5 ||
           !card.word(*this,c.word,name) || !stop(c,zero+c.arr,out.here))return false;
        label(name,out.label);
        out.run=run;int64_t departure=zero+c.dep;
        if(!card.call(*this,run,0,c) || !stop(c,zero+c.dep,out.from) ||
           !card.call(*this,run,run.count-1,c) || !stop(c,zero+c.arr,out.to))return false;
        if(!m.repeated)for(unsigned j=m.at.seq+1;j<run.count;++j){
            if(!card.call(*this,run,j,c))return false;
            if((c.flags&15)==5)continue;
            out.approximate=c.flags&16;
            out.departure=departure;
            if(j+1<run.count)out.nextDeparture=zero+c.dep;
            return stop(c,zero+c.arr,out.next);
        }
        return true;
    }
public:
    bool operator()(uint32_t pg,uint8_t* out){
        if(pg>=times.len/Page || !times.get(pg*Page,out,Page))return false;
        return pg || sd::le32(out+Page-4)==headerCrc;
    }
    bool begin(RideFiles f){
        loaded=table=UINT32_MAX;files=f;MapBytes index;
        tables=0;
        if(!f.refs || !f.open || !f.verify)return false;
        auto bytes=f.refs->index.bytes;
        if((bytes!=512 && bytes!=sizeof(directory)) || !f.open(f.ctx,0,f.refs->index,index) ||
           !index.get(0,directory,bytes) || !f.verify((const char*)directory,bytes,f.refs->index.hash) ||
           memcmp(directory,"RDI1",4) || sd::le16(directory+6)!=Capacity || !matches(directory+12,f.refs->stops))return false;
        const auto n=sd::le16(directory+4);
        if(n<4 || n>RideRefs::Tables || 48u+96u*n>bytes)return false;
        unsigned pages=0;
        for(unsigned i=0;i<n;++i){
            auto r=entry(i);auto& ref=f.refs->times[i];unsigned count=sd::le32(r+72);
            if(!matches(r,ref) || !ref.bytes || ref.bytes!=sd::le32(r+64) || pages!=sd::le32(r+68) ||
               !count || count>10000000)return false;
            pages+=(count+Capacity-1)/Capacity;
        }
        if(pages!=sd::le32(directory+8) || uint64_t(pages)*Page!=f.refs->stops.bytes ||
            !f.open(f.ctx,0,f.refs->stops,stops) || stops.len!=f.refs->stops.bytes)return false;
        tables=n;return true;
    }
    // A station name supplies an area. Match every timetable separately:
    // neither the displayed name nor a publisher's station ID is unique.
    template<class Emit> bool visits(const sd::Observation& o,unsigned early,unsigned late,Emit emit){
        for(unsigned k=0;k<tables;++k)if(covers(k,o)){
            if(!select(k))return false;
            auto status=card.locate(*this,o,450,area);
            if(status==sd::Status::OutsideDates || status==sd::Status::NoStation || status==sd::Status::OutsideArea)continue;
            if(status!=sd::Status::Ok || card.visit(*this,area,o,early,late,[&](sd::Hit h){return emit(k,h);})!=sd::Status::Ok)return false;
        }
        return true;
    }
    template<class Visit> bool journey(unsigned source,sd::Hit h,Visit visit){
        if(source>=tables || !select(source))return false;
        sd::Run r;
        return card.run(*this,h.key.run,r) && h.seq<r.count && visit(card,r,card.dayZero(h.key.day));
    }
    sd::StationCard* timetable(unsigned source){return source<tables && select(source)?&card:nullptr;}
    bool board(unsigned source,sd::Hit h,CardTrain& out){
        sd::Match m;m.at=h;m.score=0;
        return source<tables && select(source) && detail(m,sd::Event::Departure,out);
    }
    static void label(const char* name,char (&out)[32]){
        // Some feeds prefix the public number with two codes. The picker already shows both endpoints.
        const char* arrow=strstr(name," -> ");
        const char* suffix=arrow && arrow[4]?strchr(arrow+4,' '):nullptr;
        trainName(suffix && strpbrk(suffix,"0123456789")?suffix+1:name,out);
    }
    // Decode the same dated passenger and passing calls used by the flash
    // service clock. The label storage belongs to the caller, outside SPI.
    bool readCall(const CardTrain& t,int offset,StopName& name,ridebook::DatedCall& row,uint32_t& station){
        unsigned i=unsigned(int(t.match.at.seq)+offset);
        sd::Call c;
        if(t.source>=tables || i>=t.run.count || !select(t.source) || !card.call(*this,t.run,i,c))return false;
        int64_t zero=card.dayZero(t.match.at.key.day);
        if(zero+c.arr<=0 || zero+c.dep>UINT32_MAX || c.arr>c.dep || !stop(c,zero+c.arr,name))return false;
        uint8_t flags=(c.flags&15)==5?2:(c.flags&10)?4:0;
        station=c.site+1;
        row={uint32_t(name.utc),uint32_t(zero+c.dep),flags,name.name};
        return true;
    }
    bool identity(unsigned source,uint8_t (&edition)[32],uint8_t (&digest)[32])const{
        if(source>=tables)return false;
        memcpy(edition,entry(source)+32,32);memcpy(digest,entry(source),32);return true;
    }
    sd::Status near(const sd::Observation& o,NearbyStop* single=nullptr){
        for(unsigned k=0;k<tables;++k)if(covers(k,o)){
            if(!select(k))return sd::Status::Invalid;
            auto s=card.nearby(*this,o,450,area);
            if(single && s==sd::Status::Ok && area.count==1){
                char name[96];if(!card.word(*this,area.sites[0].word,name))return sd::Status::Invalid;
                trainName(name,single->name);
            }
            if(s!=sd::Status::NoStation && s!=sd::Status::OutsideArea)return s;
        }
        return sd::Status::NoStation;
    }
    // Prefer a close planet match. A better regional fit can beat a train that needs a large delay.
    // Keep a query in a single identity space: a run index from one file means nothing in another.
    bool find(const sd::StationRide& ride,TrainPage& result,CardTrain& choice,bool manual,
              unsigned source=UINT32_MAX,const sd::Match* after=nullptr,RouteAudit* audit=nullptr,
              const sd::Observation& presence={}){
        auto log=ride.observations();unsigned n=ride.size();if(!n)return false;
        sd::Observation proposed[sd::StationSearch::History];
        if(!manual && presence.utc>log[0].utc && (n==1 || presence.utc<log[1].utc)){
            std::copy_n(log,n,proposed);proposed[0]=presence;log=proposed;
        }
        result={};result.status=sd::Status::OutsideDates;
        sd::StationSearch::Observer observer{audit,source,[](void* p,unsigned table,const sd::Match& m){
            static_cast<RouteAudit*>(p)->offer(table,m);
        }};
        if(manual){
            // A station observation can update the call on this exact train.
            // Retain its identity across a bad hit or a change of edition.
            result.table=source;result.total=result.n=1;
            if(source<tables && covers(source,log[n-1])){
                if(!select(source))return false;
                sd::Match pinned;
                // The selection fixes the identity and day. An unrelated earlier stop must not veto a later call.
                auto status=search.query(card,*this,log+n-1,1,450,300,3600,answer,nullptr,&choice.match.at.key,&pinned,true,false,audit?&observer:nullptr);
                if(status==sd::Status::Invalid || status==sd::Status::BadInput)return false;
                if(status==sd::Status::Ok && pinned.score!=INT32_MAX && pinned.at.seq>=choice.match.at.seq){
                    if(!detail(pinned,log[n-1].event,choice))return false;
                    result.status=status;
                }else result.status=sd::Status::NoStation;
            }
            result.trains[0]=choice;return true;
        }
        for(unsigned k=0;k<tables;++k){
            if((after && source!=k) || !covers(k,log[n-1]))continue;
            if(!select(k))return false;
            observer.source=k;
            auto status=search.query(card,*this,log,n,450,300,3600,answer,after,nullptr,nullptr,false,ride.possibleBoarding(),
                                     audit?&observer:nullptr);
            if(status==sd::Status::Invalid || status==sd::Status::BadInput)return false;
            if(status==sd::Status::TooDense){if(!result.n)result.status=status;break;}
            if(status!=sd::Status::Ok)continue;
            result.status=status;
            if(!answer.shown || (result.n && answer.best[0].score>=choice.match.score))continue;
            result.table=k;result.n=answer.shown;result.total=answer.total;result.skipped=answer.skipped;
            for(unsigned i=0;i<result.n;++i)if(!detail(answer.best[i],log[n-1].event,result.trains[i]))return false;
            if(after)return true;
            choice=result.trains[0];
            if(choice.match.score<=900)return true;
        }
        if(result.n)return true;
        if(after)return false;
        choice={};return true;
    }
};
}
