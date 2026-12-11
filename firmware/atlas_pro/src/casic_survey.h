// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
namespace badge {
// CASIC NAV-STATUS, NAV-GPSINFO, NAV-GLNINFO, MON-HW. Each result describes one reply.
struct CasicSample {
    enum Part:uint8_t {Identity,Status,Gps,Glo,Hardware};
    enum Result:uint8_t {Ok,Timeout,Nack,Layout};
    Part part=Identity;Result result=Timeout;uint16_t size=0;uint32_t clock=UINT32_MAX;
    int32_t a=-1,b=-1,c=-1,d=-1;int16_t e=-1,f=-1;
};
class CasicSurvey {
    using S=CasicSample;
    S sample;bool waiting=false,ack=false,got=false,disabled=false,scheduled=false;uint8_t skip=0;
    S::Part next=S::Identity;uint32_t at=0,after=0;
    static uint16_t u16(const uint8_t* p){return p[0]|(uint16_t(p[1])<<8);}
    static uint32_t u32(const uint8_t* p){return u16(p)|(uint32_t(u16(p+2))<<16);}
    static uint8_t cls(S::Part k){return k==S::Identity?6:k==S::Hardware?10:1;}
    static uint8_t id(S::Part k){const uint8_t ids[]={7,0,0x20,0x22,9};return ids[k];}
    void decode(const uint8_t* p,unsigned n){
        auto& s=sample;s.size=n;s.result=S::Layout;
        if(s.part==S::Identity){if(n!=44)return;s.a=p[13];}
        else if(s.part==S::Status){
            if(n!=80 || p[6]>8)return;
            s.clock=u32(p);s.a=p[6];s.b=s.c=s.d=s.e=s.f=0;
            for(int i=0;i<70;++i){int eph=p[8+i]&15;if(eph>3){s.result=S::Layout;return;}
                if(i<32){s.b+=eph==3;s.e+=eph==2;}else if(i<56){s.c+=eph==3;s.f+=eph==2;}else s.d+=eph==3;}
        }else if(s.part==S::Hardware){
            if(n!=56 || p[20]>4)return;
            s.a=p[20];s.b=u16(p+12);auto noise=u32(p);s.c=noise<=INT32_MAX?int32_t(noise):-1;
        }else{
            if(n<8 || p[4]>32 || p[5]>p[4] || n!=8u+12u*p[4] || p[6]!=(s.part==S::Gps?0:2))return;
            s.clock=u32(p);s.a=p[4];s.b=p[5];s.c=s.d=s.e=s.f=0;
            for(unsigned i=0;i<p[4];++i){auto row=p+8+12*i;bool range=row[3]&1;
                s.c+=row[4]>0;s.d+=row[4]>=25;s.e+=range;s.f+=range && (row[2]&0xd0)==0xc0;}
        }
        s.result=S::Ok;
    }
public:
    bool busy()const{return waiting;}
    // The framing layer has already checked the complete length and additive checksum.
    void reply(uint8_t group,uint8_t msg,const uint8_t* p,unsigned n){
        if(!waiting)return;
        if(group==5 && (msg==0 || msg==1) && n==4 && p[0]==6 && p[1]==(sample.part==S::Identity?7:1)){
            ack=true;if(!msg){sample.result=S::Nack;got=true;}
        }else if(!got && group==cls(sample.part) && msg==id(sample.part)){decode(p,n);got=true;}
    }
    template<class Send,class Report> void tick(uint32_t now,bool eligible,bool fixed,Send send,Report report){
        if(!eligible){if(waiting){waiting=false;disabled=true;}return;}
        if(disabled)return;
        if(waiting){
            if(!(got && ack) && now-at<4000)return;
            waiting=false;report(sample,ack);
            // A missing acknowledgement leaves the transaction state unknown. Wait for a new power session.
            if(!ack || (next==S::Identity && sample.result!=S::Ok)){disabled=true;return;}
            if(sample.result!=S::Ok)skip|=1u<<next;
            bool wrap=false;do{if(next==S::Hardware){next=S::Status;wrap=true;}else next=S::Part(next+1);
                if((skip&30)==30){disabled=true;return;}
            }while(skip&(1u<<next));
            after=now+(wrap?(fixed?300000:60000):2500);return;
        }
        if(!scheduled){scheduled=true;after=now+12000;return;}
        if(int32_t(now-after)<0)return;
        sample=S{};sample.part=next;ack=got=false;at=now;waiting=true;
        if(next==S::Identity){const uint8_t b[]={0xba,0xce,0,0,6,7,0,0,6,7};send(b,sizeof(b));}
        else{
            // CFG-MSG rate 0xffff requests exactly one output. No rate, navigation or flash settings change.
            uint8_t b[]={0xba,0xce,4,0,6,1,cls(next),id(next),255,255,0,0,0,0};
            uint32_t sum=u32(b+2)+u32(b+6);for(int i=0;i<4;++i)b[10+i]=uint8_t(sum>>(8*i));send(b,sizeof(b));
        }
    }
};
}
