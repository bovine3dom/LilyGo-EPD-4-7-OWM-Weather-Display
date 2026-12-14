// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
namespace badge {
// Receiver evidence only. No positions, inferred fixes, or raw sentences enter this log.
struct SkyReading {
    enum {Systems=7};uint8_t systems=0,bySystem[Systems]{};int16_t listed=-1,signal=-1,over25=-1;
    int8_t best=-1,fourth=-1,quality=-1,used=-1,dimension=-1;char rmc='?',mode='?';
    uint8_t strong[2]{};
    // Type 2 uses the spare time-of-day word. Older builds leave it at UINT32_MAX.
    uint32_t split()const{
        return bySystem[0] | (uint32_t(bySystem[1])<<8) | (uint32_t(strong[0])<<16) | (uint32_t(strong[1])<<24);
    }
};
class GnssSky {
    static constexpr uint32_t Fresh=5500;
    struct Seen {uint32_t t=0;bool valid=false;void mark(uint32_t now){t=now;valid=true;}bool fresh(uint32_t now)const{return valid && now-t<=Fresh;}};
    // A positive signal is useful on its own. For zero signals require
    // a complete list, including a valid single-page empty list.
    struct Burst {
        Seen complete;
        uint32_t first=0;
        uint8_t next=0,pages=0,declared=0,signal=0,received=0;
        bool note(uint32_t now,int page,int total,int count,unsigned sig,unsigned vehicles){
            if(page==1){first=now;next=1;pages=total;declared=count;signal=sig;received=0;}
            if(page!=next || total!=pages || count!=declared || signal!=sig || now-first>2200){
                next=0;return false;
            }
            received+=vehicles;++next;
            if(page==total && received==declared && (declared || total==1)){complete.mark(now);return true;}
            return false;
        }
    } bursts[SkyReading::Systems];
    // One entry per talker, vehicle and signal. Two GSV signals from one satellite count as one vehicle.
    struct SV {
        uint32_t at=0;uint16_t key=0;uint8_t sig=0,cn=0;
#ifdef H752_GNSS_LAB
        uint16_t az=361;uint8_t el=0;bool blank=false;
#endif
    };SV sv[128]{};
    Seen groups[SkyReading::Systems],gga,gsa,rmc;int q=-1,used=-1,dim=-1;char valid='?',mode='?';
    static int decimal(const char* p,int max){if(!*p)return -1;int n=0;for(;*p;++p){if(*p<'0' || *p>'9')return -1;n=n*10+(*p-'0');if(n>max)return -1;}return n;}
    static int system(const char* h){
        const char* names[]={"GP","GL","GA","GB","GQ","GI","GN"};
        if(!strncmp(h,"BD",2))return 3;
        if(!strncmp(h,"QZ",2))return 4;
        for(int i=0;i<SkyReading::Systems;++i)if(!strncmp(h,names[i],2))return i;
        return -1;
    }
    SV* save(uint32_t now,int key,int signal,int power){
        SV* dest=nullptr;for(auto& x:sv){if(x.key==key && x.sig==signal){dest=&x;break;}
            if(!x.key || now-x.at>Fresh)dest=&x;}
        if(dest)*dest={now,uint16_t(key),uint8_t(signal),uint8_t(power)};
        return dest;
    }
public:
#ifdef H752_GNSS_LAB
    template<class Visit> void directions(uint32_t now,Visit visit)const{
        // A 5.5 s window is useful for the RF summary. Use a tighter window for a moving train.
        constexpr unsigned Window=2200;
        bool distinct=false;
        for(int i=0;i<6;++i)if(groups[i].fresh(now) && now-groups[i].t<=Window)distinct=true;
        for(auto& x:sv){
            unsigned group=x.key/1024;
            if(!x.key || now-x.at>Window || !groups[group].fresh(now) || (group==6 && distinct))continue;
            bool best=true;
            auto rank=[](const SV& v){return 2*v.cn+(v.el>0);};
            for(auto& other:sv)if(other.key==x.key && now-other.at<=Window &&
                (rank(other)>rank(x) || (rank(other)==rank(x) && &other<&x))){best=false;break;}
            if(best)visit(group,x.key%1024,x.az,x.el,x.cn,x.blank);
        }
    }
#endif
    uint32_t lists=0,completeLists=0;
    enum Ant {Unreported,Init,Unknown,Ok,Short,Open};Ant antenna=Unreported;bool casicText=false,ubloxText=false;
    static const char* antName(Ant a){const char* n[]={"unreported","init","unknown","ok","short","open"};return n[a];}
    void note(char* const* f,unsigned n,uint32_t now){
        if(!n || strlen(f[0])!=6)return;
        const char* type=f[0]+3;
        if(!strcmp(type,"TXT") && n>=5){auto s=f[4];
            if(strstr(s,"CASIC") || strstr(s,"AT6558"))casicText=true;
            if(strstr(s,"u-blox") || strstr(s,"U-BLOX"))ubloxText=true;
            if(!strncmp(s,"ANTENNA ",8) || !strncmp(s,"ANTSTATUS=",10)){
                if(strstr(s,"OPEN"))antenna=Open;else if(strstr(s,"SHORT"))antenna=Short;else if(strstr(s,"OK"))antenna=Ok;
                else if(strstr(s,"INIT"))antenna=Init;else antenna=Unknown;}
        }else if(!strcmp(type,"GGA") && n>=9){q=decimal(f[6],9);used=decimal(f[7],99);gga.mark(now);}
        else if(!strcmp(type,"RMC") && n>=3){valid=!strcmp(f[2],"A")?'A':!strcmp(f[2],"V")?'V':'?';mode=n>12 && strlen(f[12])==1?*f[12]:'?';rmc.mark(now);}
        else if(!strcmp(type,"GSA") && n>=3){dim=decimal(f[2],3);if(dim<1)dim=-1;gsa.mark(now);}
        else if(!strcmp(type,"GSV") && n>=4){int sys=system(f[0]+1),pages=decimal(f[1],32),page=decimal(f[2],32),decl=decimal(f[3],99);
            unsigned fields=n-4;if(sys<0 || page<1 || page>pages || decl<0 || fields>17 || fields%4>1)return;
            unsigned sig=fields%4?uint8_t(f[n-1][0]):0,vehicles=0;groups[sys].mark(now);
            for(unsigned k=4;k+3<n;k+=4){int id=decimal(f[k],999),cn=decimal(f[k+3],99);
                if(id<=0 || (cn<0 && *f[k+3]))continue;
                auto dest=save(now,sys*1024+id,sig,std::max(0,cn));
                if(!dest)continue;
                ++vehicles;
#ifdef H752_GNSS_LAB
                dest->blank=cn<0;
                int el=decimal(f[k+1],90),az=decimal(f[k+2],360);
                if(el>0 && az>=0){dest->el=el;dest->az=az;}
#endif
            }
            lists+=page==1;completeLists+=bursts[sys].note(now,page,pages,decl,sig,vehicles);
        }
    }
    // A buffered fix can ask about an earlier instant than the latest
    // sentence. Only save() reclaims slots. Queries preserve the live sky.
    SkyReading sample(uint32_t now) const {SkyReading r;
        if(gga.fresh(now)){r.quality=q;r.used=used;}if(gsa.fresh(now))r.dimension=dim;if(rmc.fresh(now)){r.rmc=valid;r.mode=mode;}
        for(int i=0;i<SkyReading::Systems;++i)if(groups[i].fresh(now))r.systems|=1u<<i;
        if(!r.systems)return r;
        r.listed=r.signal=r.over25=0;int top[4]{};uint16_t keys[128];uint8_t vals[128];int n=0;
        for(const auto& x:sv){if(!x.key || now-x.at>Fresh)continue;int group=x.key/1024;
            if(!(r.systems&(1<<group)) || (group==6 && (r.systems&63)))continue; // mixed and per-system lists can repeat a vehicle
            int i=0;while(i<n && keys[i]!=x.key)++i;if(i==n){keys[n]=x.key;vals[n++]=x.cn;}else vals[i]=std::max(vals[i],x.cn);}
        r.listed=n;for(int i=0;i<n;++i){int cn=vals[i];if(!cn)continue;++r.signal;
            unsigned group=keys[i]/1024;++r.bySystem[group];
            if(cn>=25){++r.over25;if(group<2)++r.strong[group];}
            for(auto& v:top)if(cn>v)std::swap(cn,v);}
        if(!r.signal)for(int i=0;i<SkyReading::Systems;++i){
            if(i==6 && (r.systems&63))break;
            if((r.systems&(1<<i)) && !bursts[i].complete.fresh(now))r.signal=r.over25=-1;
        }
        r.best=top[0]?top[0]:-1;r.fourth=top[3]?top[3]:-1;return r;
    }
};
}
