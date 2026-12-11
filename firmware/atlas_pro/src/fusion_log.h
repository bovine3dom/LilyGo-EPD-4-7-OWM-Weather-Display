// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/rail_fusion.hpp"
namespace badge {
// Keep outage returns and the start of large disagreements while the laptop is closed.
// A periodic baseline goes to the live console only. No raw receiver coordinates are stored here.
class FusionLog {
public:
    struct Row {uint32_t ms,age;int line,run;bool platform;float observed,predicted,planned;ridebook::Innovation residual;};
    static constexpr unsigned Limit=32;
private:
    Row ring[Limit]{};unsigned head=0,n=0;uint32_t reported=0;bool have=false,large=false;int line=-2,run=-1;
public:
    template<class Emit> void add(const Row& r,Emit emit){
        if(!r.residual.ok)return;
        bool jump=fabsf(r.residual.positionZ)>=3 || fabsf(r.residual.speedZ)>=3 || fabsf(r.residual.paceZ)>=3;
        bool changed=r.line!=line || r.run!=run;
        bool event=r.age>10000 || (jump && (changed || !large));
        if(event){ring[head]=r;head=(head+1)%Limit;n=std::min(n+1,Limit);}
        if(!have || changed || event || r.ms-reported>=30000){emit(r);reported=r.ms;have=true;}
        line=r.line;run=r.run;large=jump;
    }
    template<class Emit> void each(Emit emit)const{for(unsigned i=0;i<n;++i)emit(ring[(head+Limit-n+i)%Limit]);}
};
}
