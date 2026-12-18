// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "device_schedule.hpp"
namespace ridebook {
constexpr unsigned SavedSlots=8;
enum class Save {Ok,Failed};
constexpr unsigned VisitRows=5;
inline unsigned sheetsFor(unsigned visits){return std::max(1u,(visits+VisitRows-1)/VisitRows);}
// Wire offsets for TRP1. Create a view only after checking the length and CRC.
struct SavedRide {
    uint8_t bytes[MaxRecord]{};unsigned count=0,rank=0,sheet=0;bool ok=false;
    unsigned visits()const{return bytes[6];}
    void label(char (&s)[32])const{std::memcpy(s,bytes+60,bytes[7]);s[bytes[7]]=0;}
    Visit visit(unsigned i)const{auto p=bytes+60+bytes[7]+i*13;uint64_t t=uint64_t(u32(p+4))*1000;
        return {u32(p),t,t+uint64_t(u32(p+8))*1000,bool(p[12]&1),bool(p[12]&2)};}
};
template<class Store> void readHistory(Store& store,unsigned page,SavedRide& out,bool byRide=false){
    struct Entry{uint32_t seq;unsigned slot,sheets;};Entry list[SavedSlots];unsigned n=0,total=0;
    out.ok=false;out.count=0;
    for(unsigned i=0;i<SavedSlots;++i){
        int size=store.read(i,out.bytes,sizeof(out.bytes));if(size<0)return;if(!size)continue;
        if(!valid_record(out.bytes,size))return;
        uint32_t seq=u32(out.bytes+8);if(!seq || (seq-1)%SavedSlots!=i)return;
        unsigned sheets=sheetsFor(out.visits());total+=sheets;list[n++]={seq,i,sheets};
    }
    if(!n){out.ok=true;return;}
    for(unsigned a=1;a<n;++a){Entry next=list[a];unsigned j=a;
        while(j && list[j-1].seq<next.seq){list[j]=list[j-1];--j;}list[j]=next;}
    unsigned i=0;
    if(byRide){i=page%n;page=0;}
    else{page%=total;while(page>=list[i].sheets)page-=list[i++].sheets;}
    int len=store.read(list[i].slot,out.bytes,sizeof(out.bytes));
    if(len<=0 || !valid_record(out.bytes,len) || u32(out.bytes+8)!=list[i].seq)return;
    out.count=n;out.rank=i+1;out.sheet=page;out.ok=true;
}
// Store::read returns 0 for an unused slot, -1 for a storage error, or a full record length.
// Each confirmed save commits one key. An uncertain acknowledgement reuses its reserved sequence.
template<class Store>
Save saveRide(Store& store,const RideMeter& meter,Identity id,uint32_t& reserved){
    uint8_t buf[MaxRecord],check[MaxRecord];uint32_t newest=0,seqs[SavedSlots]{};
    for(unsigned i=0;i<SavedSlots;++i){
        int n=store.read(i,buf,sizeof(buf));
        if(n<0 || (n && !valid_record(buf,n)))return Save::Failed;
        if(n){uint32_t s=u32(buf+8);if(!s || (s-1)%SavedSlots!=i)return Save::Failed;
            seqs[i]=s;newest=std::max(newest,s);}
    }
    if(!reserved){if(newest==UINT32_MAX)return Save::Failed;reserved=newest+1;}
    unsigned slot=(reserved-1)%SavedSlots;
    if(newest>reserved || (newest==reserved && seqs[slot]!=reserved))return Save::Failed;
    id.sequence=reserved;auto n=encode_record(buf,sizeof(buf),meter,id);
    if(!n || !valid_record(buf,n) || !store.write(slot,buf,n) ||
       store.read(slot,check,sizeof(check))!=int(n) || std::memcmp(buf,check,n))return Save::Failed;
    return Save::Ok;
}
}
