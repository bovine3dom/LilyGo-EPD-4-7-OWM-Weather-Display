// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "casic_survey.h"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace badge {
// This experiment targets the 38-row CFG-MSG table on the field L76K. All changes are volatile.
class ReceiverLab {
    enum Step {Idle,Pair,First,Initial,Quiet,QuietCheck,Control,ControlOff,RangeOn,RangeCheck,RangeOff,GeometryOn,GeometryCheck,Restore,Final,Recovery};
    struct Table {
        uint32_t rows[64]{};unsigned n=0;bool ack=false,bad=false;
        void add(uint32_t v){auto end=rows+n,at=std::lower_bound(rows,end,v&0xffff0000u);
            if(n==64 || (at!=end && (*at>>16)==(v>>16))){bad=true;return;}std::move_backward(at,end,end+1);*at=v;++n;}
        int rate(unsigned c,unsigned id)const{for(unsigned i=0;i<n;++i)if((rows[i]>>16)==(c*256+id))return int(rows[i]&65535);return -1;}
        bool known(int gsv,int meas,int geo)const{return n==38 && ack && !bad && rate(0x4e,3)==gsv && rate(1,0x20)==0 && rate(3,0x10)==meas && rate(3,0x11)==geo;}
        uint32_t signature()const{uint32_t h=2166136261u;for(unsigned i=0;i<n;i++)for(unsigned j=0;j<32;j+=8)h=(h^uint8_t(rows[i]>>j))*16777619u;return h?h:1;}
    } got;
    Step phase=Idle;bool tested=false,recovery=false,attempted=false,controlOk=false,rangeOk=false,geometryOk=false,glo=false;
    unsigned attempts=0,streak=0,observed=0,fixed=0,meas=0,svpos=0,ctrl=0,validPr=0,acks=0,naks=0,tries=0;
    uint32_t expected=0,due=0,nextPair=0,lastAt=0,lastUtc=UINT32_MAX,lastTry=0;
    uint32_t pairTicks[3]{};unsigned pairMask=0;bool paired=false;
    static uint32_t le(const uint8_t* d){return d[0]|(uint32_t(d[1])<<8)|(uint32_t(d[2])<<16)|(uint32_t(d[3])<<24);}
    template<class Send> static void packet(Send send,uint8_t c,uint8_t id,int rate=-1){
        uint8_t b[14]={0xba,0xce,uint8_t(rate<0?0:4),0,uint8_t(rate<0?c:6),uint8_t(rate<0?id:1)};unsigned tail=6;
        if(rate>=0){b[6]=c;b[7]=id;b[8]=uint8_t(rate);b[9]=uint8_t(rate>>8);tail=10;}
        uint32_t sum=le(b+2)+(rate<0?0:le(b+6));for(int i=0;i<4;i++)b[tail+i]=uint8_t(sum>>(8*i));send(b,tail+4);}
    template<class Send> static void restore(Send f){packet(f,1,0x20,0);packet(f,3,0x10,0);packet(f,3,0x11,0);packet(f,0x4e,3,1);}
    void step(Step s,uint32_t now,unsigned dwell){phase=s;due=now+dwell;observed=fixed=acks=naks=0;if(event)event(*this,"begin");}
    template<class Send> void poll(Step s,uint32_t now,Send f,unsigned dwell){got={};step(s,now,dwell);packet(f,6,1);}
    bool readingTable()const{return phase==Initial || phase==QuietCheck || phase==RangeCheck || phase==GeometryCheck || phase==Final;}
    bool heldFix()const{return observed>=2 && observed==fixed;}
    void idle(uint32_t now,bool usb=true){phase=Idle;nextPair=now+(usb?22000u:62000u);}
public:
    uint32_t round=0;unsigned checksumErrors=0,partialFrames=0,badSizes=0;
    unsigned windowGga[3]{},windowFixed[3]{}; // Control, range-rate readback and geometry-rate readback.
    unsigned posValid=0,solUsed=0,clockFlags=0,channelValid=0,channelOrbits=0;
    void (*data)(uint32_t,uint32_t,CasicSample::Part,const uint8_t*,unsigned)=nullptr;
    void (*event)(const ReceiverLab&,const char*)=nullptr;bool (*cookie)(uint32_t)=nullptr;
    const char* state()const{static const char* n[]={"waiting","nav-pair","fixed-one-shot","initial-table","quiet","quiet-table","periodic-control","control-off","ranges-on","ranges-table","ranges-off","geometry-on","geometry-table","restore","final-table","recovery"};return n[phase];}
    unsigned seen()const{return observed;}unsigned fixes()const{return fixed;}unsigned controls()const{return ctrl;}
    unsigned ranges()const{return meas;}unsigned positions()const{return svpos;}unsigned validRanges()const{return validPr;}
    unsigned entries()const{return got.n;}unsigned ackCount()const{return acks;}unsigned nackCount()const{return naks;}
    int tableRate(unsigned c,unsigned id)const{return got.rate(c,id);}bool acked()const{return got.ack;}
    unsigned count()const{return attempts;}bool restoring()const{return expected!=0;}bool complete()const{return tested;}bool active()const{return phase!=Idle;}
    unsigned pairParts()const{return pairMask;}bool sameTick()const{return paired;}bool glonass()const{return glo;}uint32_t pairTime()const{return pairTicks[0];}
    void resetPending(uint32_t signature){expected=signature;recovery=signature!=0;}
    void gga(bool valid){++observed;fixed+=valid;if(!valid)streak=0;}
    // Feed the time of a dated RMC and measured GGA pair. Either sentence may arrive first.
    void fix(uint32_t now,uint32_t utc){if(utc==lastUtc && now-lastAt<1900)return;
        unsigned dt=lastUtc==UINT32_MAX?0:(86400000u+utc-lastUtc)%86400000u;
        streak=streak && dt>=700 && dt<=1400 && now-lastAt<=2400?std::min(1000u,streak+1):1;
        lastUtc=utc;lastAt=now;}
    void frame(uint32_t now,uint8_t c,uint8_t id,const uint8_t* p,unsigned n){
        if(readingTable() && c==6 && id==1 && n==4){got.add((uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)|p[2]|(uint32_t(p[3])<<8));return;}
        if(c==5 && (id==0 || id==1) && n==4 && p[0]==6 && p[1]==1){if(id)++acks;else ++naks;
            if(readingTable()){if(id)got.ack=true;else got.bad=true;}return;}
        CasicSample::Part part;int slot=-1;
        if(c==3 && id==0x10){++meas;part=CasicSample::Ranges;
            if(n>=16 && p[11]<=32 && n==16u+32*p[11]){for(unsigned i=0;i<p[11];i++){auto r=p+16+32*i;double pr;memcpy(&pr,r,8);validPr+=bool(r[30]&1) && std::isfinite(pr) && pr>0;}}else ++badSizes;}
        else if(c==3 && id==0x11){++svpos;part=CasicSample::Before;if(n<16 || p[10]>32 || n!=16u+48*p[10])++badSizes;}
        else if(c==1 && active() && (id==0x20 || id==0x22)){part=id==0x20?CasicSample::Gps:CasicSample::Glo;
            if(n>=8 && p[4]<=32 && p[5]<=p[4] && n==8u+12*p[4] && p[6]==(id==0x20?0:2)){
                ++ctrl;if((id==0x22)==glo){slot=1;channelValid=channelOrbits=0;for(unsigned i=0;i<p[4];++i){auto r=p+8+12*i;
                    if(r[3]&1){++channelValid;channelOrbits+=(r[2]&0xd0)==0xc0;}}}}else ++badSizes;}
        else if(c==1 && active() && id==2){part=CasicSample::Sol;if(n==72 && p[4]<=8 && p[5]<=8){slot=0;posValid=p[4];solUsed=p[8];}else ++badSizes;}
        else if(c==1 && active() && id==0x11){part=CasicSample::Clock;if(n==64){slot=2;clockFlags=p[glo?63:31];}else ++badSizes;}
        else return;
        if(data && n)data(now,round,part,p,n);
        if(phase==Pair && slot>=0 && !paired){pairTicks[slot]=le(p);pairMask|=1u<<slot;
            if(pairMask==7 && pairTicks[0]==pairTicks[1] && pairTicks[0]==pairTicks[2]){paired=true;if(event)event(*this,"same-tick");}}
    }
    template<class Send> void interrupt(uint32_t now,Send f){if(expected){restore(f);recovery=true;tries=0;}idle(now);streak=0;lastUtc=UINT32_MAX;}
    template<class Send> void tick(uint32_t now,bool usb,Send f,bool fieldBudget=false,bool runRangeTrial=true){
        bool allowed=usb || fieldBudget;
        bool stable=streak>=5 && now-lastAt<=1800;
        if(!allowed && expected && !recovery)interrupt(now,f);
        if(phase==Idle){
            if(expected){round=now;restore(f);step(Recovery,now,1400);return;}
            if(runRangeTrial && !tested && attempts<3 && allowed && stable && (!attempted || now-lastTry>=120000)){
                round=lastTry=now;attempted=true;meas=svpos=ctrl=validPr=tries=0;controlOk=rangeOk=geometryOk=false;
                for(int i=0;i<3;i++)windowGga[i]=windowFixed[i]=0;
                step(First,now,2000);packet(f,3,0x10,65535);return;}
            if(int32_t(now-nextPair)>=0){round=now;glo=nextPair!=0 && !glo;paired=false;pairMask=0;
                step(Pair,now,3300);packet(f,1,2,65535);packet(f,1,glo?0x22:0x20,65535);packet(f,1,0x11,65535);}return;
        }
        if(int32_t(now-due)<0)return;
        if(event)event(*this,"end");
        switch(phase){
        case Pair:idle(now,usb);break;
        case First:poll(Initial,now,f,4200);break;
        case Initial:
            if(!allowed || !stable || !got.known(1,0,0) || !cookie || !cookie(got.signature())){idle(now,usb);break;}
            expected=got.signature();++attempts;step(Quiet,now,1400);packet(f,0x4e,3,0);break;
        case Quiet:poll(QuietCheck,now,f,3100);break;
        case QuietCheck:
            if(!got.known(0,0,0)){restore(f);step(Restore,now,1400);break;}
            ctrl=0;step(Control,now,3500);packet(f,1,0x20,1);break;
        case Control:windowGga[0]=observed;windowFixed[0]=fixed;controlOk=ctrl>=1 && heldFix();step(ControlOff,now,1200);packet(f,1,0x20,0);break;
        case ControlOff:step(RangeOn,now,2400);packet(f,3,0x10,1);break;
        case RangeOn:poll(RangeCheck,now,f,7200);break;
        case RangeCheck:windowGga[1]=observed;windowFixed[1]=fixed;rangeOk=got.known(0,1,0) && heldFix() && stable;step(RangeOff,now,1400);packet(f,3,0x10,0);break;
        case RangeOff:step(GeometryOn,now,2400);packet(f,3,0x11,1);break;
        case GeometryOn:poll(GeometryCheck,now,f,7200);break;
        case GeometryCheck:windowGga[2]=observed;windowFixed[2]=fixed;geometryOk=got.known(0,0,1) && heldFix() && stable;restore(f);step(Restore,now,1500);break;
        case Recovery:case Restore:poll(Final,now,f,4200);break;
        case Final:
            if(got.known(1,0,0) && got.signature()==expected && cookie && cookie(0)){
                expected=0;tested=!recovery && controlOk && rangeOk && geometryOk;
                if(event)event(*this,recovery?"recovered":tested?"fixed-test-restored":"partial-test-restored");
                recovery=false;idle(now,usb);break;}
            ++tries;recovery=true;restore(f);step(Recovery,now,tries<3?1400:120000);break;
        default:break;
        }
    }
};
}
