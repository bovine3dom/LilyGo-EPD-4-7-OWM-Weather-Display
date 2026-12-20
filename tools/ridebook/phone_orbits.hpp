// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include "gps_forecast.hpp"
#include "phase_fit.hpp"

namespace ridebook::pixel {
// GPS L1 C/A. IS-GPS-200N, figure 20-1 and tables 20-I to 20-IV.
// Use double for orbital angles, clock correction and Earth-centred coordinates.
// Subtract simultaneous code times in integer nanoseconds before conversion.
constexpr double C=299792458.,Omega=7.2921151467e-5,Pi=3.141592653589793;
constexpr int64_t WeekNs=604800000000000LL,EpochMs=315964800000LL;
inline double weekDelta(double t){return t>302400?t-604800:t< -302400?t+604800:t;}
inline int64_t diffNs(int64_t t){return t>WeekNs/2?t-WeekNs:t< -WeekNs/2?t+WeekNs:t;}
struct XYZ {
    double x=0,y=0,z=0;
    XYZ operator-(XYZ b)const{return {x-b.x,y-b.y,z-b.z};}
    XYZ operator*(double k)const{return {x*k,y*k,z*k};}
    double dot(XYZ b)const{return x*b.x+y*b.y+z*b.z;}
    double norm()const{return sqrt(dot(*this));}
};
inline XYZ ecef(double lat,double lon,double h){
    double a=lon*(Pi/180),b=lat*(Pi/180),s=sin(b),c=cos(b);
    constexpr double e2=.0066943799901413165;
    double n=6378137/sqrt(1-e2*s*s);
    return {(n+h)*c*cos(a),(n+h)*c*sin(a),((1-e2)*n+h)*s};
}
inline double geometric(XYZ site,XYZ sv){
    // Rotate from transmit to receive frame during the flight of the signal.
    double d=(site-sv).norm();
    for(int i=0;i<2;++i){
        double s=Omega*d/C,c=1-.5*s*s;
        d=(site-XYZ{c*sv.x+s*sv.y,c*sv.y-s*sv.x,sv.z}).norm();
    }
    return d;
}
struct Orbit {
    unsigned week=0,toc=0,toe=0;
    double af0=0,af1=0,af2=0,tgd=0,crs=0,dn=0,m0=0,cuc=0,e=0,cus=0,root=0;
    double cic=0,node=0,cis=0,tilt=0,crc=0,omega=0,nodeRate=0,tiltRate=0;
    static double sign(uint32_t x,unsigned bits){return x>>(bits-1)?double(x)-double(1ULL<<bits):double(x);}
    static uint32_t pair(const uint32_t* p){return (p[0]<<24)|p[1];}
    static double angle(const uint32_t* p){return sign(pair(p),32)*(Pi*0x1p-31);}
    bool decode(const uint32_t* a,const uint32_t* b,const uint32_t* c){
        week=a[2]>>14;toc=(a[7]&65535)*16;toe=(b[9]>>8)*16;
        af0=sign(a[9]>>2,22)*0x1p-31;af1=sign(a[8]&65535,16)*0x1p-43;
        af2=sign(a[8]>>16,8)*0x1p-55;tgd=sign(a[6]&255,8)*0x1p-31;
        crs=sign(b[2]&65535,16)/32;dn=sign(b[3]>>8,16)*(Pi*0x1p-43);m0=angle(b+3);
        cuc=sign(b[5]>>8,16)*0x1p-29;e=pair(b+5)*0x1p-33;cus=sign(b[7]>>8,16)*0x1p-29;root=pair(b+7)*0x1p-19;
        cic=sign(c[2]>>8,16)*0x1p-29;node=angle(c+2);cis=sign(c[4]>>8,16)*0x1p-29;tilt=angle(c+4);
        crc=sign(c[6]>>8,16)/32;omega=angle(c+6);nodeRate=sign(c[8],24)*(Pi*0x1p-43);
        tiltRate=sign((c[9]>>2)&16383,14)*(Pi*0x1p-43);
        return root>5000 && root<5300 && e<=.03 && toc<604800 && toe<604800;
    }
    bool valid(unsigned w,double tow)const{
        return root>0 && (w&1023)==week && fabs(weekDelta(tow-toe))<=7200 && fabs(weekDelta(tow-toc))<=7200;
    }
    XYZ transmit(double tx,double& correction)const{
        double a=root*root,clock=0,tk=0,E=0;
        for(int i=0;i<2;++i){
            double t=tx-clock,dt=weekDelta(t-toc);tk=weekDelta(t-toe);
            double mean=m0+(sqrt(3.986005e14/(a*a*a))+dn)*tk;
            E=mean;
            for(int j=0;j<4;++j)E+=(mean-E+e*sin(E))/(1-e*cos(E));
            clock=af0+dt*(af1+dt*af2)-tgd-4.442807633e-10*e*root*sin(E);
        }
        correction=clock*C;
        double phi=atan2(sqrt(1-e*e)*sin(E),cos(E)-e)+omega;
        double s=sin(2*phi),c=cos(2*phi),u=phi+cus*s+cuc*c;
        double r=a*(1-e*cos(E))+crs*s+crc*c,inc=tilt+tiltRate*tk+cis*s+cic*c;
        double lon=node+(nodeRate-Omega)*tk-Omega*toe;
        double x=r*cos(u),y=r*sin(u);
        return {x*cos(lon)-y*cos(inc)*sin(lon),x*sin(lon)+y*cos(inc)*cos(lon),y*sin(inc)};
    }
};
struct Orbits {
    struct Channel {
        uint32_t words[3][10]{},at[3]{};
        uint8_t issue=0,mask=0,activeIssue=0;
        Orbit active;
        bool unhealthy=false;
        // Keep the decoded issue while a replacement is still incomplete.
        uint32_t activeWords[3][10]{};
        unsigned freshParts(uint32_t now)const{
            unsigned parts=mask;
            for(unsigned j=0;j<3;++j)if(now-at[j]>7200000)parts&=~(1u<<j);
            return parts;
        }
    } channels[32];
    ForecastPage forecast;
    bool predicted(unsigned sv,int64_t utc)const{
        return forecast.covers(utc) && forecast.contains(sv) && !channels[sv-1].unhealthy;
    }
    // Android GPS_L1CA: ten big-endian slots. The HAL checks parity.
    // D30* from the preceding slot determines the data polarity.
    bool receive(unsigned sv,unsigned sub,unsigned status,const uint8_t* bytes,uint32_t now){
        if(!sv || sv>32 || !sub || sub>3 || (status!=1 && status!=2))return false;
        uint32_t w[10];bool inv=false;
        for(unsigned j=0;j<10;++j){
            auto p=bytes+4*j;
            uint32_t x=(uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)|(p[2]<<8)|p[3];
            if(!j)inv=((x>>22)&255)==0x74;
            w[j]=((x>>6)&0xffffff)^(inv?0xffffff:0);inv=x&1;
        }
        return accept(sv,sub,w,now);
    }
    bool accept(unsigned sv,unsigned sub,const uint32_t (&w)[10],uint32_t now){
        if(!sv || sv>32 || !sub || sub>3 || (w[0]>>16)!=0x8b || ((w[1]>>2)&7)!=sub)return false;
        auto& ch=channels[sv-1];
        if((w[1]&64) || (sub==1 && ((w[2]>>2)&63))){
            ch.mask=0;ch.active={};ch.unhealthy=true;return false;
        }
        if(sub==1)ch.unhealthy=false;
        unsigned issue=w[sub==1?7:sub==2?2:9]>>16;
        if(ch.issue!=issue){ch.issue=issue;ch.mask=0;}
        ch.mask=ch.freshParts(now);
        memcpy(ch.words[sub-1],w,sizeof w);ch.at[sub-1]=now;ch.mask|=1u<<(sub-1);
        if(ch.mask!=7)return false;
        Orbit fresh;
        if(!fresh.decode(ch.words[0],ch.words[1],ch.words[2]))return false;
        ch.active=fresh;ch.activeIssue=ch.issue;
        memcpy(ch.activeWords,ch.words,sizeof ch.words);
        return true;
    }
    // Show retained subframes and the active issue separately. A broadcast
    // change can leave an older orbit in use while the new set builds up.
    template<class Emit> void inspect(uint32_t now,int64_t utcMs,Emit emit)const{
        int64_t gps=(utcMs-EpochMs)/1000+18;
        for(unsigned i=0;i<32;++i){
            auto& ch=channels[i];unsigned parts=ch.freshParts(now);
            bool ready=gps>0 && ch.active.valid(gps/604800,gps%604800);
            if(parts || ready)emit(i+1,ch.issue,parts,ready?int(ch.activeIssue):-1);
        }
    }
    unsigned ready(int64_t utcMs,unsigned ahead=0)const{
        int64_t gps=(utcMs-EpochMs)/1000+18; // UTC is only a week/cache label.
        unsigned n=0;
        if(gps>0)for(unsigned i=0;i<32;++i){
            auto available=[&](int64_t t){return channels[i].active.valid(t/604800,t%604800) ||
                predicted(i+1,t+PredictedGps::Origin);};
            n+=available(gps) && available(gps+ahead);
        }
        return n;
    }
};
struct Code {
    // The phone sets bits 50 and 51 in the seven-byte time. Bit 52 in
    // the ride file records the source of the coarse satellite state.
    static constexpr int64_t NoTow=1LL<<50,Ambiguous=1LL<<51,Wall=1LL<<52;
    int64_t txNs=0;
    float offsetNs=0,uncertaintyNs=0,cn=0,rate=0,rateSigma=0;
    unsigned sv=0;
    int64_t rawNs()const{return txNs&(NoTow-1);}
    bool phase()const{return txNs&(NoTow|Ambiguous);}
    bool valid()const{
        return sv && sv<=32 && !(txNs&~(2*Wall-1)) && rawNs()<WeekNs &&
               (!(txNs&Wall) || phase()) && uncertaintyNs>=0 && fabs(offsetNs)<WeekNs;
    }
};
struct Epoch {
    static constexpr unsigned Limit=32;
    uint32_t at=0;
    int64_t utcMs=0;
    unsigned n=0;
    Code rows[Limit];
    // Estimate a common *transmit* epoch for orbit propagation only. A
    // partial code never acquires the integer milliseconds of this clock.
    struct Timing {int64_t ns;bool wall;};
    Timing timing()const{
        int64_t gps=(utcMs-EpochMs+18000)*1000000,offsets[Limit];
        unsigned count=0;bool complete=false;
        for(unsigned i=0;i<n;++i){
            auto& m=rows[i];
            if(!m.valid() || (m.txNs&(Code::NoTow|Code::Wall)) || (complete && m.phase()))continue;
            auto delta=diffNs(m.rawNs()-gps%WeekNs);
            delta-=llround(m.offsetNs);
            if(llabs(delta)>5000000000LL)continue;
            if(!complete && !m.phase()){complete=true;count=0;}
            offsets[count++]=delta;
        }
        if(!count)return {gps-75000000,true};
        std::sort(offsets,offsets+count);
        return {gps+(offsets[(count-1)/2]+offsets[count/2])/2,false};
    }
};
// Freeze the satellite state available at delivery. Retain the original
// code, range rate, signal strength, uncertainty and orbit provenance so a
// future replay can use different weights without any future ephemeris.
struct RangeObservation {
    Code m;
    XYZ xyz,velocity;
    double correction=0,drift=0;
    int32_t forecastAge=0;
    static constexpr uint32_t Broadcast=16,Unresolved=17;
    uint32_t ura=Unresolved;
    bool resolve(const Code& code,int64_t utcMs,const Orbits& nav,Epoch::Timing time){
        *this={};m=code;
        if(!m.valid() || (m.txNs&Code::Wall) || utcMs<=EpochMs || utcMs/1000>UINT32_MAX)return false;
        int64_t gps=(utcMs-EpochMs+18000)*1000000;
        int64_t at=gps+diffNs(m.rawNs()-gps%WeekNs);
        if(m.phase()){
            at=time.ns+llround(m.offsetNs);
            if(time.wall)m.txNs|=Code::Wall;
        }else if(llabs(gps-at)>5000000000LL)return false;
        auto week=at/WeekNs;
        double tx=(at%WeekNs)*1.e-9;
        const auto& live=nav.channels[m.sv-1].active;
        Orbit predicted;
        bool broadcast=live.valid(week,tx);
        if(broadcast)ura=Broadcast;
        else{
            auto utc=at/1000000000+PredictedGps::Origin;
            if(!nav.predicted(m.sv,utc))return false;
            auto& r=nav.forecast.records[m.sv-1];
            r.decode(predicted);ura=r.ura();forecastAge=utc-nav.forecast.start;
        }
        auto& e=broadcast?live:predicted;
        xyz=e.transmit(tx,correction);
        if(m.phase() || (m.rateSigma>0 && std::isfinite(m.rate))){
            double plus,minus;
            velocity=e.transmit(tx+.5,plus)-e.transmit(tx-.5,minus);
            drift=plus-minus;
        }
        return true;
    }
};
struct RangeNoise {
    float codeM=20,weakM=45,rateMps=2,ratePower=.2f;
    float power=.50f,seconds=12,tail=4,solutionSeconds=.75f;
    // Use the advertised upper accuracy and a tunable clock drift allowance.
    // The drift term is in metres per day squared. Adjacent epochs share it.
    float forecastScale=1,clockDrift=.20f;
    // Extra range noise and common orbit-time uncertainty for code locks.
    float phaseM=35,phasePower=.5f,coarseSeconds=.025f,wallSeconds=1;
    double forecastSigma(unsigned ura,double days)const{
        constexpr float metres[]={2.4f,3.4f,4.85f,6.85f,9.65f,13.65f,24,48,96,192,384,768,1536,3072,6144,12288};
        return hypot(forecastScale*metres[ura],clockDrift*days*days);
    }
    float weight(float gap,uint32_t solutionMs=UINT32_MAX)const{
        float independent=1;
        if(solutionMs!=UINT32_MAX && solutionSeconds>0){
            float d=solutionMs*(.001f/solutionSeconds);
            independent=-expm1f(-.5f*d*d);
        }
        return power*independent*(gap<0?1.f:-expm1f(-gap/seconds));
    }
};
// One simultaneous callback, one common receiver clock and one clock drift.
// For two signals this gives the variance of their difference. For more,
// the shared reference satellite contributes once. One code alone is neutral.
class RangePanel {
    friend class LocalCodes;
    struct Sample {
        XYZ xyz,velocity;
        double range=0,rate=0,precision=0,ratePrecision=0;
        float seconds=0,drift=0;
    };
    Sample obs[Epoch::Limit];
    double phaseBase=0;
    double range(unsigned i)const{return obs[i].range+(i<timed?0:phaseBase);}
    template<class T> struct Fit {
        T mean=0,weight=0,cost=0,slope=0,var=0,cov=0;
        // Marginalise a single shared height (or along-track speed) error.
        // Its projection on each line of sight can have either sign.
        void add(T residual,T w,T projection){
            if(!(w>0))return;
            T delta=residual-mean,d=projection-slope;
            weight+=w;mean+=w*delta/weight;slope+=w*d/weight;
            cost+=w*delta*(residual-mean);
            var+=w*d*(projection-slope);
            cov+=w*d*(residual-mean);
        }
        T loss(T tail)const{
            return T(.5)*std::log1p(var)+std::log1p(std::max(T(0),cost-cov*cov/(1+var))/tail);
        }
    };
    // Score full codes first. Their receiver-clock and height posterior
    // supplies one uncertain reference for all the partials. A bad phase
    // can never wrap a valid absolute difference or erase its likelihood.
    template<class T> struct Codes {
        Fit<T> full;
        PhaseFit<T> phase;
        T centre=0,scale=1;
        void addPhase(T residual,T w,T h,T t,bool first){
            if(first && full.weight>0){
                centre=full.cov/(1+full.var);scale=1/std::sqrt(1+full.var);
                phase.add(full.mean,full.weight,0,0);
            }
            T delta=h-full.slope;
            phase.add(residual-delta*centre,w,delta*scale,t);
        }
        T loss(const RangeNoise& noise,bool partial)const{
            return full.loss(noise.tail)+(partial?noise.phasePower*phase.loss(noise.tail):0);
        }
    };
public:
    unsigned n=0,predictions=0,timed=0;
    RangeNoise noise;
    struct Reference {uint32_t seen=0;int64_t first=0;double offset=0;};
    void add(const RangeObservation& r,Reference& ref){
        auto& m=r.m;
        if(!n){timed=0;phaseBase=0;}
        if(n>=Epoch::Limit || r.ura>RangeObservation::Broadcast || !m.valid() || (ref.seen&(1u<<(m.sv-1))) ||
           !std::isfinite(m.cn) || !std::isfinite(r.xyz.x+r.xyz.y+r.xyz.z+r.correction))return;
        if(m.phase() && !std::isfinite(r.drift+r.velocity.x+r.velocity.y+r.velocity.z))return;
        if(!m.phase() && !timed){
            ref.first=m.txNs;ref.offset=m.offsetNs;
            phaseBase=(ref.first%1000000-ref.offset)*.299792458;
        }
        ref.seen|=1u<<(m.sv-1);
        double extra=0;
        if(r.ura<RangeObservation::Broadcast){
            extra=noise.forecastSigma(r.ura,r.forecastAge/86400.);++predictions;
        }
        unsigned index=m.phase()?n:timed++;
        if(index<n)obs[n]=obs[index];
        ++n;
        auto& o=obs[index];
        o.xyz=r.xyz;o.velocity=r.velocity;
        o.seconds=0;o.drift=0;
        double error=m.uncertaintyNs*.299792458;
        if(m.phase()){
            o.range=(std::remainder(double(m.offsetNs),1.e6)-m.rawNs()%1000000)*.299792458+r.correction;
            o.seconds=(m.txNs&Code::Wall)?noise.wallSeconds:noise.coarseSeconds;
            o.drift=r.drift;
            error=hypot(error,noise.phaseM);
        }else o.range=(double(diffNs(ref.first-m.txNs))+m.offsetNs-ref.offset)*.299792458+r.correction;
        double fade=noise.weakM*exp(-m.cn/20);
        o.precision=1/(noise.codeM*noise.codeM+error*error+fade*fade+extra*extra);
        o.rate=o.ratePrecision=0;
        if(m.rateSigma>0 && std::isfinite(m.rate+r.drift+r.velocity.x+r.velocity.y+r.velocity.z)){
            o.rate=m.rate+r.drift;
            o.ratePrecision=1/(noise.rateMps*noise.rateMps+m.rateSigma*m.rateSigma+extra*extra/(3600.*3600.));
        }
    }
    template<class Emit> bool prepare(const Epoch& epoch,const Orbits& nav,Emit emit){
        n=predictions=timed=0;Reference ref;
        if(epoch.n>Epoch::Limit || epoch.utcMs<=EpochMs || epoch.utcMs/1000>UINT32_MAX)return false;
        auto time=epoch.timing();
        for(unsigned i=0;i<epoch.n;++i){
            RangeObservation r;
            if(r.resolve(epoch.rows[i],epoch.utcMs,nav,time))add(r,ref);
            emit(i,r);
        }
        return n>=2;
    }
    bool prepare(const Epoch& epoch,const Orbits& nav){
        return prepare(epoch,nav,[](unsigned,const RangeObservation&){});
    }
    double cost(XYZ site,XYZ velocity={},float heightSigma=0,XYZ speedError={},bool useRate=true)const{
        Codes<double> code;Fit<double> drift;
        auto up=site*(heightSigma/site.norm());
        for(unsigned i=0;i<n;++i){
            const auto& o=obs[i];
            double distance=geometric(site,o.xyz);
            auto ray=(o.xyz-site)*(1/distance);
            if(i<timed)code.full.add(o.range-distance,o.precision,ray.dot(up));
            else code.addPhase(range(i)-distance,o.precision,ray.dot(up),
                               (ray.dot(o.velocity)-o.drift)*o.seconds,i==timed);
            if(useRate && o.ratePrecision>0){
                double rate=ray.dot(o.velocity-velocity);
                drift.add(o.rate-rate,o.ratePrecision,ray.dot(speedError));
            }
        }
        return code.loss(noise,n>timed)+noise.ratePower*drift.loss(noise.tail);
    }
};
}
