// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/phone_orbits.hpp"
#include <algorithm>

namespace badge {
// A sleeping L76K can retain a plausible but slow time. Check actual GGA
// epochs after each correction. An AID-INI acknowledgement only confirms
// receipt. The independent calendar must agree before a receiver restart.
struct ReceiverTime {
    enum Action { None, Seed, Hot, Verified, Failed };
    struct Budget {
        uint32_t last=0;
        bool used=false;
        bool take(uint32_t now){
            if(used && now-last<120000)return false;
            last=now;used=true;return true;
        }
    };
    uint32_t seen=0,changed=0,sample=0;
    int32_t skew=0;
    unsigned bad=0,stage=0;
    bool waiting=false,done=false;
    static int32_t delta(uint32_t tod,int64_t utcMs){
        return int32_t((tod+129600000-utcMs%86400000)%86400000)-43200000;
    }
    template<class Trusted>
    Action check(Budget& budget,uint32_t now,int64_t utcMs,uint32_t at,uint32_t tod,
                 bool fixed,bool searching,bool alreadyHot,Trusted trusted){
        if(done)return None;
        if(fixed){done=true;waiting=false;return None;}
        if(!searching || now-at>1500){bad=0;return None;}
        if(at==seen)return None;
        seen=at;
        // A cold receiver can emit a GGA with an empty time field.
        if(waiting){
            if(at-changed<1500)return None;
            waiting=false;changed=now;return Seed;
        }
        if(tod>=86400000 || utcMs<1577836800000LL || utcMs>=2147483648000LL){bad=0;return None;}
        auto d=delta(tod,utcMs-(now-at));
        bool coherent=at-sample>=500 && at-sample<=3500 && std::abs(d-skew)<1500;
        sample=at;skew=d;
        if(std::abs(d)<120000){
            bad=0;
            if(stage && std::abs(d)<5000){done=true;return Verified;}
            return None;
        }
        bad=coherent?bad+1:1;
        if(bad<3 || (stage && now-changed<6000))return None;
        bad=0;changed=now;
        // One hot restart per search preserves broadcast orbits. A later
        // supply cycle can have a new clock error after another long nap.
        if(stage==2 || !trusted()){done=true;return Failed;}
        if(!stage){stage=alreadyHot?2:1;return Seed;}
        if(!budget.take(now)){done=true;return Failed;}
        waiting=true;stage=2;return Hot;
    }
};

// Volatile L76K assistance only. The caller verifies the receiver family and
// UART rate. Feed at most one frame per tick so reception and UI work continue.
struct ReceiverAid {
    using Frame=ridebook::pixel::PredictedGps;
    using Nav=ridebook::pixel::Orbits;
    ReceiverTime clock;
    uint32_t powered=0,last=0,slot=0,issued=0;
    unsigned next=0,sent=0,broadcasts=0;
    bool positioned=false,hotPending=false,hotSent=false;
    // Endurance retains the identity of the receiver it switched off. Give
    // this L76K one hot restart just after power returns. Never reset a fix.
    static constexpr uint32_t HotStartMs=150,HotDeadlineMs=1200,HotTrialMs=15000;
    template<class Send> void hot(uint32_t now,bool fixed,bool idle,Send send){
        if(!hotPending)return;
        auto age=now-powered;
        if(fixed || age>=HotDeadlineMs){hotPending=false;return;}
        if(!idle || age<HotStartMs)return;
        hotPending=false;
        hotSent=send("$PCAS10,0*1C\r\n");
    }
    struct Hint {double lat=0,lon=0;float uncertainty=0;};
    struct Responses {
        unsigned init=0,records=0,rejected=0,lastSv=0;
        uint32_t rejectMask=0;
        void sending(unsigned sv){lastSv=sv;}
        void take(unsigned cls,unsigned id,const uint8_t* p,unsigned n){
            if(cls!=5 || id>1 || n!=4)return;
            if(p[0]==11 && p[1]==1)id?++init:++rejected;
            if(p[0]==8 && p[1]==7){
                if(id)++records;
                else{
                    ++rejected;
                    // ACK identifies a message type. Associate it with the most
                    // recent paced write for diagnostics only.
                    if(lastSv && lastSv<=32)rejectMask|=1u<<(lastSv-1);
                }
                lastSv=0;
            }
        }
    };
    static void put(uint8_t* p,uint32_t v,unsigned n=4){
        for(unsigned j=0;j<n;++j)p[j]=v>>(8*j);
    }
    static void seal(uint8_t* b,unsigned size,unsigned cls,unsigned id){
        b[0]=0xba;b[1]=0xce;put(b+2,size,2);b[4]=cls;b[5]=id;
        uint32_t sum=Frame::get32(b+2);
        for(unsigned i=0;i<size;i+=4)sum+=Frame::get32(b+6+i);
        put(b+6+size,sum);
    }
    static bool initial(uint8_t (&b)[66],int64_t utcMs,Hint h){
        static_assert(sizeof(double)==8 && sizeof(float)==4);
        memset(b,0,sizeof b);
        int64_t gps=utcMs-Frame::Origin*1000;
        double tow=(gps%604800000)*.001;
        float uncertainty=2.f;
        auto p=b+6;
        memcpy(p+24,&tow,8);memcpy(p+40,&uncertainty,4);
        put(p+52,gps/604800000,2);p[55]=2; // GPS time, full week
        if(std::abs(h.lat)<=90 && std::abs(h.lon)<=180 && h.uncertainty>0 && std::isfinite(h.uncertainty)){
            memcpy(p,&h.lat,8);memcpy(p+8,&h.lon,8);memcpy(p+36,&h.uncertainty,4);
            p[55]|=0x21; // geodetic position with its own uncertainty
        }
        seal(b,56,11,1);
        return p[55]&1;
    }
    // Encode an opportunistic LNAV issue at its original integer resolution.
    static Frame live(const Nav::Channel& ch,unsigned sv){
        Frame r;auto p=r.bytes+6;
        auto a=ch.activeWords[0],b=ch.activeWords[1],c=ch.activeWords[2];
        using O=ridebook::pixel::Orbit;
        put(p+4,O::pair(b+7));put(p+8,O::pair(b+5));put(p+12,O::pair(c+6));
        put(p+16,O::pair(b+3));put(p+20,O::pair(c+4));put(p+24,O::pair(c+2));
        put(p+28,int32_t(O::sign(c[8],24)));put(p+32,b[3]>>8,2);
        put(p+34,int32_t(O::sign((c[9]>>2)&16383,14)),2);
        put(p+36,b[5]>>8,2);put(p+38,b[7]>>8,2);put(p+40,c[6]>>8,2);
        put(p+42,b[2],2);put(p+44,c[2]>>8,2);put(p+46,c[4]>>8,2);
        put(p+48,b[9]>>8,2);put(p+50,a[2]>>14,2);put(p+52,a[7]&65535);
        put(p+56,int32_t(O::sign(a[9]>>2,22)));put(p+60,a[8],2);
        p[62]=a[8]>>16;p[63]=a[6];put(p+64,((a[2]&3)<<8)|(a[7]>>16),2);
        p[66]=(a[2]>>8)&15;p[68]=sv;p[69]=3;
        uint32_t sum=0;for(unsigned i=4;i<72;i+=4)sum+=Frame::get32(p+i);
        put(p,sum);seal(r.bytes,72,8,7);return r;
    }
    bool sending()const{return next>0 && next<=32;}
    template<class Send> void tick(const Nav& nav,uint32_t now,int64_t utcMs,Hint h,bool fixed,Send send){
        auto utc=utcMs/1000;
        if(now-powered<HotDeadlineMs || utc<1577836800 || utc>INT32_MAX){next=0;return;}
        auto& page=nav.forecast;
        if(!page.covers(utc)){next=0;return;}
        // Keep a receiver that already has a solution on its own broadcast
        // orbits, including a brief loss of lock in the same forecast slot.
        if(fixed){slot=page.reference;issued=page.start;next=0;return;}
        // Preserve the live broadcast set during the initial hot search.
        // Fall back to the same checked forecast if that search stalls.
        if(hotSent && now-powered<HotTrialMs)return;
        if(page.reference!=slot || page.start!=issued){
            uint8_t b[66];positioned=initial(b,utcMs,h);
            slot=page.reference;issued=page.start;next=1;sent=broadcasts=0;
            send(b,sizeof b);last=now;return;
        }
        // A position can follow a clock-only startup. The receiver already
        // has this slot, so update just AID-INI after the last paced record.
        if(!positioned && next>32 && h.uncertainty>0 && now-last>=25){
            uint8_t b[66];
            if(initial(b,utcMs,h)){positioned=true;send(b,sizeof b);last=now;}
            return;
        }
        // Allow AID-INI to settle before the first record. Drain incoming
        // NMEA and acknowledgement bytes in the normal loop throughout.
        if(!sending() || now-last<(next==1?300u:25u))return;
        int64_t gps=utc-Frame::Origin;
        while(next<=32){
            auto sv=next++;auto& ch=nav.channels[sv-1];
            if(ch.unhealthy)continue;
            Frame f;
            if(ch.active.valid(gps/604800,gps%604800)){
                f=live(ch,sv);if(!f.intact())continue;
                ++broadcasts;
            }else if(page.contains(sv))f=page.records[sv-1];
            else continue;
            send(f.bytes,sizeof f.bytes);last=now;++sent;return;
        }
    }
};
}
