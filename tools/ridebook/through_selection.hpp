// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ride_session.hpp"
namespace ridebook {
// Run indices and distances are local to each field table. Carry a manual choice only across
// a verified through call: same published number, date, place, arrival and departure in UTC.
struct ThroughSelection {
    struct Call{uint32_t id,arr,dep;};Call calls[64];unsigned n=0;uint32_t date=0;char label[32]{};
    void take(const Timetable& tt,RunKey chosen,const StationPlaces& places){
        n=0;auto q=tt.plan(chosen);auto s=tt.label(chosen.run);size_t len=std::strlen(s),digits=0;
        while(digits<len && s[len-1-digits]>='0' && s[len-1-digits]<='9')++digits;
        if(q.typical || !q.n || q.n>64 || digits<3 || len>=sizeof(label))return;
        date=chosen.date;std::memcpy(label,s,len+1);
        for(unsigned j=0;j<q.n;++j)if(!(q.flags(j)&3))calls[n++]={places.canonical(q.stop(j).id),uint32_t(q.publishedArr(j)),uint32_t(q.dep(j))};
    }
    RunKey on(const Timetable& tt,Position measured,const StationPlaces& places)const{
        RunKey found;if(!n || !measured.utc)return found;
        for(int i=0;*tt.label(i);++i){if(std::strcmp(label,tt.label(i)))continue;RunKey key{i,date};auto q=tt.plan(key);
            if(q.typical || q.at(measured,0,true).phase==Phase::Unknown)continue;
            bool shared=false;for(unsigned j=0;j<q.n && !shared;++j){if(q.flags(j)&3)continue;
                uint32_t id=places.canonical(q.stop(j).id);
                for(unsigned k=0;k<n;++k)if(calls[k].id==id && calls[k].arr==q.publishedArr(j) && calls[k].dep==q.dep(j)){shared=true;break;}}
            if(shared){if(found.run>=0)return {};found=key;}}
        return found;
    }
};
}
