// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "device_schedule.hpp"

namespace ridebook {
struct PickerEnd {const char* name;uint32_t seconds;bool whole;bool utc=false;};
struct PickerRoute {PickerEnd from,to;};
// Immutable service-day metadata. A missing side uses the clearly labelled mapped boundary.
class PickerEnds {
    const uint8_t *dirs=nullptr,*refs=nullptr,*pairs=nullptr,*spans=nullptr,*names=nullptr;
    unsigned tables=0;
public:
    bool open(const uint8_t* b,size_t len){
        tables=0;if(!b || len<24 || std::memcmp(b,"SEN1",4))return false;
        auto nt=u32(b+4),nr=u32(b+8),np=u32(b+12),ns=u32(b+16),nz=u32(b+20);
        if(!nt || nt>256 || !nr || nr>250000 || !np || np>=0x8000 || ns>=0x8000 || !nz || nz>=65535 ||
           24+12*nt+2*nr+8*np+10*ns+nz!=len)return false;
        dirs=b+24;refs=dirs+12*nt;pairs=refs+2*nr;spans=pairs+8*np;names=spans+10*ns;
        if(names[0] || names[nz-1])return false;
        unsigned at=0;for(unsigned i=0;i<nt;++i){auto d=dirs+12*i;auto count=u32(d+8);
            if(u32(d+4)!=at || !count || count>nr-at)return false;
            at+=count;}
        if(at!=nr)return false;
        for(unsigned i=0;i<np;++i)for(unsigned j:{0u,4u}){unsigned k=u16(pairs+i*8+j);
            if(k!=65535 && k && (k>=nz || names[k-1] || !names[k] || !std::memchr(names+k,0,std::min(39u,nz-k))))return false;}
        bool start=true;uint32_t last=0;
        for(unsigned i=0;i<ns;++i){auto s=spans+10*i;unsigned ref=u16(s+8);auto first=u32(s);
            if((ref&0x7fff)>=np || first>u32(s+4) || (!start && first<=last))return false;
            start=ref&0x8000;last=u32(s+4);}
        if(!start)return false;
        for(unsigned i=0;i<nr;++i){unsigned ref=u16(refs+2*i),k=ref&0x7fff;
            if(ref&0x8000){if(k>=ns || (k && !(u16(spans+10*(k-1)+8)&0x8000)))return false;}
            else if(k>=np)return false;}
        tables=nt;return true;
    }
    PickerRoute route(const Timetable& tt,RunKey key,const RunPlan& p)const{
        if(!p.n)return {{"",0,false},{"",0,false}};
        PickerRoute out{{tt.name(p.stop(0).id),p.clock(p.dep(0)),false},
                        {tt.name(p.stop(p.n-1).id),p.clock(p.arr(p.n-1)),false}};
        for(unsigned i=0;i<tables;++i){auto d=dirs+12*i;if(u32(d)!=tt.checksum || unsigned(key.run)>=u32(d+8))continue;
            unsigned ref=u16(refs+2*(u32(d+4)+key.run));
            if(ref&0x8000){auto s=spans+10*(ref&0x7fff);
                for(;;s+=10){unsigned next=u16(s+8);
                    if(key.date>=u32(s) && key.date<=u32(s+4)){ref=next&0x7fff;break;}
                    if(key.date<u32(s) || (next&0x8000))return out;}}
            auto pair=pairs+8*ref;
            auto set=[&](PickerEnd& end,unsigned j,int sign){unsigned k=u16(pair+j);
                if(k==65535)return;
                int mins=int(end.seconds/60)+sign*int(u16(pair+j+2));if(mins<0 || mins>=6000)return;
                if(k)end.name=(const char*)names+k;
                end.seconds=uint32_t(mins)*60;end.whole=true;};
            set(out.from,0,-1);set(out.to,4,1);break;
        }
        return out;
    }
};
}
