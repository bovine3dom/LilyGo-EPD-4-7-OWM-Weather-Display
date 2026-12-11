// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
namespace badge {
struct CasicSample {
    // Values 0..4 are also in the first field edition of ride record 9.
    enum Part:uint8_t {Identity,Status,Gps,Glo,Hardware,Clock,Pv,Sol,Before,Ranges,After,GpsEph,GloEph,Parts};
    enum Result:uint8_t {Ok,Timeout,Nack,Layout};
    Part part=Identity;Result result=Timeout;uint16_t size=0;uint32_t clock=UINT32_MAX;
    int32_t a=-1,b=-1,c=-1,d=-1;int16_t e=-1,f=-1;
    static constexpr unsigned MaxPayload=16+48*32;
    static const char* name(Part k){static const char* names[]={"identity","orbits","gps","glo","hardware","clock","pv","sol","sv-before","ranges","sv-after","gps-eph","glo-eph"};return names[k];}
};
class CasicSurvey {
    using S=CasicSample;
    S sample;bool waiting=false,ack=false,got=false,disabled=false,scheduled=false,raw=false,reference=false,beginRound=true;
    uint16_t skip=0;unsigned debits=0;S::Part next=S::Identity;uint32_t at=0,after=0,round=0,refAt=0;
    static uint16_t u16(const uint8_t* p){return p[0]|(uint16_t(p[1])<<8);}
    static uint32_t u32(const uint8_t* p){return u16(p)|(uint32_t(u16(p+2))<<16);}
    static uint8_t cls(S::Part k){return k==S::Identity?6:k==S::Hardware?10:k>=S::GpsEph?8:k>=S::Before?3:1;}
    static uint8_t id(S::Part k){const uint8_t ids[]={7,0,0x20,0x22,9,0x11,3,2,0x11,0x10,0x11,7,8};return ids[k];}
    static bool geometry(S::Part k){return k==S::Before || k==S::After;}
    bool omit(S::Part k)const{
        if(k>=S::Clock && !raw)return true;
        if(k>=S::GpsEph && (!(skip&(1u<<S::Before)) || (skip&(1u<<S::Ranges))))return true;
        return skip&(1u<<k);
    }
    void decode(const uint8_t* p,unsigned n){
        auto& s=sample;s.size=n;s.result=S::Layout;
        if(s.part==S::Identity){if(n!=44)return;s.a=p[13];}
        else if(s.part==S::Status){
            if(n!=80 || p[6]>8)return;
            s.clock=u32(p);s.a=p[6];s.b=s.c=s.d=s.e=s.f=0;
            for(int i=0;i<70;++i){int eph=p[8+i]&15;if(eph>3)return;
                if(i<32){s.b+=eph==3;s.e+=eph==2;}else if(i<56){s.c+=eph==3;s.f+=eph==2;}else s.d+=eph==3;}
        }else if(s.part==S::Hardware){
            if(n!=56 || p[20]>4)return;
            s.a=p[20];s.b=u16(p+12);auto noise=u32(p);s.c=noise<=INT32_MAX?int32_t(noise):-1;
        }else if(s.part==S::Gps || s.part==S::Glo){
            if(n<8 || p[4]>32 || p[5]>p[4] || n!=8u+12u*p[4] || p[6]!=(s.part==S::Gps?0:2))return;
            s.clock=u32(p);s.a=p[4];s.b=p[5];s.c=s.d=s.e=s.f=0;
            for(unsigned i=0;i<p[4];++i){auto row=p+8+12*i;bool range=row[3]&1;
                s.c+=row[4]>0;s.d+=row[4]>=25;s.e+=range;s.f+=range && (row[2]&0xd0)==0xc0;}
        }else if(s.part==S::Pv || s.part==S::Sol){
            if(n!=(s.part==S::Pv?80u:72u) || p[4]>8 || p[5]>8)return;
            s.clock=u32(p);s.a=p[4];s.b=p[5];s.c=p[s.part==S::Pv?7:8];
        }else if(s.part==S::Clock){if(n!=64)return;s.clock=u32(p);}
        else if(s.part>=S::GpsEph){if(n!=(s.part==S::GpsEph?72u:68u))return;}
        else {bool ranges=s.part==S::Ranges;
            if(n<16)return;
            unsigned count=p[ranges?11:10];if(count>32 || n!=16+count*(ranges?32u:48u))return;
            s.a=count;if(ranges){s.b=s.c=0;s.d=p[12];for(unsigned i=0;i<count;++i){auto row=p+16+32*i;
                if(row[30]&1){++s.b;s.c+=row[20]==0;}}}
        }
        s.result=S::Ok;
    }
public:
    bool busy()const{return waiting;}
    uint32_t roundId()const{return round;}
    bool wantReference(uint32_t now)const{return reference && now-refAt<=12000;}
    // Save checksum-valid payloads before the UART buffer is reused. Keep unknown layouts for offline inspection.
    template<class Save> void reply(uint8_t group,uint8_t msg,const uint8_t* p,unsigned n,Save save){
        if(!waiting)return;
        if(group==5 && (msg==0 || msg==1) && n==4 && p[0]==6 && p[1]==(sample.part==S::Identity?7:1)){
            ack=true;if(!msg){sample.result=S::Nack;got=true;}
        }else if(!got && group==cls(next) && msg==id(next)){
            decode(p,n);got=true;
            if(raw && n && n<=S::MaxPayload && next!=S::Identity && next!=S::Hardware)debits+=save(round,next,p,n);
        }
    }
    template<class Send,class Report> void tick(uint32_t now,bool eligible,bool fixed,Send send,Report report,bool space=false){
        if(!eligible){if(waiting){waiting=false;disabled=true;}return;}
        if(disabled)return;
        if(waiting){
            if(!(got && ack) && now-at<5000)return;
            waiting=false;report(sample,ack);
            if(!ack || (next==S::Identity && sample.result!=S::Ok)){disabled=true;return;}
            // Some supported data messages have no output while the receiver acquires signals. Retry an acknowledged timeout.
            if(sample.result==S::Nack || sample.result==S::Layout){skip|=1u<<next;if(geometry(next))skip|=(1u<<S::Before)|(1u<<S::After);}
            bool wrap=false;for(unsigned tries=0;;){
                if(next==S::GloEph){next=S::Status;wrap=true;}else next=S::Part(next+1);
                if(!omit(next))break;
                if(++tries>=S::Parts){disabled=true;return;}
            }
            // An acknowledged one-shot on each side of the measurements gives time-tagged geometry for a bracket.
            // Each stored 54-byte fragment buys four seconds of cooldown (at most ~900 raw slots/hour).
            uint32_t wait=wrap?(raw?60000u:fixed?300000u:60000u):next==S::Ranges || next==S::After?0u:2500u;
            if(wrap){beginRound=true;if(debits*4000u>wait)wait=debits*4000u;}
            after=now+wait;return;
        }
        if(!scheduled){scheduled=true;after=now+12000;return;}
        if(int32_t(now-after)<0)return;
        if(beginRound && next!=S::Identity){beginRound=false;round=now;raw=space;debits=0;}
        if(raw && next>=S::Sol && next<=S::After){reference=true;refAt=now;}
        sample=S{};sample.part=next;ack=got=false;at=now;waiting=true;
        if(next==S::Identity){const uint8_t b[]={0xba,0xce,0,0,6,7,0,0,6,7};send(b,sizeof(b));}
        else{
            // CFG-MSG rate 0xffff: one output. Preserve receiver configuration and normal NMEA rates.
            uint8_t b[]={0xba,0xce,4,0,6,1,cls(next),id(next),255,255,0,0,0,0};
            uint32_t sum=u32(b+2)+u32(b+6);for(int i=0;i<4;++i)b[10+i]=uint8_t(sum>>(8*i));send(b,sizeof(b));
        }
    }
};
}
