// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "card_schedule.h"

namespace badge::card {
// Optional, signed-off at build time with the application. Each accelerator
// identifies its *input* object. A new card can still use the ordinary SD path.
inline Part quickAtlas{};
inline Part quickLayer(const char tag[5],const ObjectRef& ref){
    auto p=quickAtlas.p;size_t left=quickAtlas.len;
    if(!p || left<4 || memcmp(p,"QAT1",4) || !ref.bytes)return {};
    p+=4;left-=4;
    while(left>=40){
        unsigned n=sd::le32(p+36);if(n>left-40)return {};
        if(!memcmp(p,tag,4) && RideLookup::matches(p+4,ref))return {p+40,n};
        p+=40+n;left-=40+n;
    }
    return {};
}

class NameIndex {
    static constexpr unsigned Radix=37,Buckets=Radix+Radix*Radix+Radix*Radix*Radix;
    const uint8_t* index=nullptr;
    static constexpr size_t Directory=(Buckets+1)*4;
    size_t bytes=0;
public:
    Part open(const ObjectRef& ref){
        auto file=quickLayer("KEY1",ref);
        if(file.len<4+Directory)return {};
        auto length=sd::le32(file.p);
        if(length<52 || length>file.len-4-Directory)return {};
        auto p=file.p+4+length;
        if(sd::le32(p+Buckets*4)!=file.len-4-Directory-length)return {};
        index=p;bytes=file.len-4-Directory-length;
        return {file.p+4,length};
    }
    // Short queries have pre-ranked answers. For other queries intersect
    // the smallest posting list with the ordinary name test in station order.
    Part candidates(const char* query)const{
        if(!index || !*query)return {};
        Part best{};
        for(unsigned i=0;query[i];++i){
            unsigned k=0;
            for(unsigned j=i;j<i+3 && query[j];++j){
                char c=query[j];unsigned digit=c>='a' && c<='z'?c-'a':c>='0' && c<='9'?26+c-'0':c==' '?36:37;
                if(digit>=Radix)return {};
                k=k*Radix+digit+1;
            }
            unsigned a=sd::le32(index+4*(k-1)),b=sd::le32(index+4*k);
            if(a>b || b>bytes || (a|b)&1)return {};
            if(!best.p || b-a<best.len)best={index+Directory+a,b-a};
            if(!best.len || !query[i+1] || !query[i+2] || !query[i+3])break;
        }
        return best;
    }
};
}
