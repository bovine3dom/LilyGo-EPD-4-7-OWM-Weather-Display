// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gnss_sky.h"
#include "receiver_aid.h"
#include "casic_survey.h"
#ifdef H752_GNSS_LAB
#include "receiver_lab.h"
#endif
#include <new>
namespace badge {
// Three empty-payload queries. They do not set a configuration, save flash, or restart a receiver.
struct ReceiverProbe {
    enum Family {Unidentified,Casic,Ublox};Family family=Unidentified;
    int mask=-1,model=-1,fixMode=-1,minSv=-1,minCn=-1,minElev=-91;
    int interference=-1,noise=-1,agc=-1,cw=-1,antPower=-1;GnssSky::Ant antenna=GnssSky::Unreported;
    CasicSurvey survey;
    ReceiverAid::Responses assistance;
#ifdef H752_GNSS_LAB
    inline static ReceiverLab* lab=nullptr; // One physical UART. Preserve the observer across rail transitions.
#endif
    bool tried=false;unsigned cfgReplies=0,rfReplies=0,verReplies=0;
    const char* name()const{return family==Casic?"CASIC":family==Ublox?"u-blox":"unconfirmed";}
private:
    uint8_t bytes[CasicSample::MaxPayload+10];unsigned pos=0,need=0;uint32_t last=0;
    static uint16_t u16(const uint8_t* b){return uint16_t(b[0])|(uint16_t(b[1])<<8);}
    static uint32_t u32(const uint8_t* b){return uint32_t(u16(b))|(uint32_t(u16(b+2))<<16);}
    template<class Save> void finish(Save save){auto p=bytes+6;if(bytes[0]==0xba){unsigned size=u16(bytes+2);uint32_t sum=u32(bytes+2);
            for(unsigned k=0;k<size;k+=4)sum+=u32(p+k);
            if(sum!=u32(p+size)){
#ifdef H752_GNSS_LAB
                if(lab)++lab->checksumErrors;
#endif
                return;}
#ifdef H752_GNSS_LAB
            if(lab)lab->frame(last,bytes[4],bytes[5],p,size);
#endif
            assistance.take(bytes[4],bytes[5],p,size);
            survey.reply(bytes[4],bytes[5],p,size,save);
            if(bytes[4]!=6 || bytes[5]!=7 || size!=44)return;
            family=Casic;mask=p[13];model=p[4];fixMode=p[5];minSv=p[6];minCn=p[8];minElev=int8_t(p[11]);++cfgReplies;
        }else{uint8_t a=0,b=0;for(unsigned i=2;i<need-2;++i){a+=bytes[i];b+=a;}
            if(a!=bytes[need-2] || b!=bytes[need-1] || bytes[2]!=0x0a)return;
            unsigned size=u16(bytes+4);
            if(bytes[3]==4 && size>=40 && (size-40)%30==0){family=Ublox;++verReplies;}
            if(bytes[3]!=0x38 || size<28 || p[0]!=0 || !p[1] || size!=4u+24u*p[1])return;
            for(unsigned i=0;i<p[1];++i){auto f=p+4+i*24;if(f[0])continue;family=Ublox;++rfReplies;interference=f[1]&3;
                const GnssSky::Ant codes[]={GnssSky::Init,GnssSky::Unknown,GnssSky::Ok,GnssSky::Short,GnssSky::Open};
                antenna=f[2]<5?codes[f[2]]:GnssSky::Unknown;antPower=f[3];noise=u16(f+12);agc=u16(f+14);cw=f[16];break;}
        }}
public:
    // Consume binary frames separately so a payload can never masquerade as an NMEA sentence.
    void reset(){this->~ReceiverProbe();new(this) ReceiverProbe;}
    bool byte(uint8_t c,uint32_t now){return byte(c,now,[](auto,auto,auto*,auto){return 0u;});}
    template<class Save> bool byte(uint8_t c,uint32_t now,Save save){if(pos && now-last>500){
#ifdef H752_GNSS_LAB
            if(lab && pos>=2 && bytes[0]==0xba)++lab->partialFrames;
#endif
            pos=0;}
        if(pos==1 && c!=(bytes[0]==0xba?0xce:0x62))pos=0;
        if(!pos && c!=0xba && c!=0xb5)return false;
        last=now;bytes[pos++]=c;
        if(pos==6){bool cas=bytes[0]==0xba;unsigned size=u16(bytes+(cas?2:4));
            if(size>(cas?CasicSample::MaxPayload:512u) || (cas && size%4)){
#ifdef H752_GNSS_LAB
                if(lab && cas)++lab->badSizes;
#endif
                pos=0;return true;}need=6+size+(cas?4:2);}
        if(pos>=6 && pos==need){finish(save);pos=0;}
        return true;
    }
    template<class Send> void poll(Send send){
        static constexpr uint8_t cas[]={0xba,0xce,0,0,6,7,0,0,6,7}; // CFG-NAVX poll
        static constexpr uint8_t ver[]={0xb5,0x62,0x0a,0x04,0,0,0x0e,0x34}; // MON-VER
        static constexpr uint8_t rf[]={0xb5,0x62,0x0a,0x38,0,0,0x42,0xd0}; // MON-RF
        if(family!=Ublox)send(cas,sizeof(cas));
        if(family!=Casic){if(!verReplies)send(ver,sizeof(ver));send(rf,sizeof(rf));}
        tried=true;
    }
};
struct SkyLog {
    struct Row {uint32_t ms,frames;SkyReading sky;int8_t usb,light,view;};
    static constexpr unsigned Slots=360;Row rows[Slots];unsigned head=0,count=0;uint32_t last=0;
    void add(const Row& r){if(count && r.ms-last<10000)return;last=r.ms;rows[head]=r;head=(head+1)%Slots;if(count<Slots)++count;}
    template<class F> void each(F f)const{for(unsigned i=0;i<count;++i)f(rows[(head+Slots-count+i)%Slots]);}
};
}
