// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace badge::eco {
// Relative millisecond deadlines. All intervals are much shorter than half a millis() wrap.
constexpr uint32_t Horizon=300000, SnapshotMs=600000;
inline uint32_t left(uint32_t interval,uint32_t elapsed){return elapsed>=interval?0:interval-elapsed;}
inline uint32_t ms(float seconds){return uint32_t(std::clamp(seconds*1000.f,0.f,float(Horizon)));}
struct Span {float lo=0,hi=0;bool bore=false;};
struct Scene {
    float mpp=40,mps=0,chain=-1,sigma=NAN,speedSigma=NAN;
    int dir=0;bool visible=false,model=false,trusted=false,platform=false,station=false,goodSky=false,weakSky=false,open=false;
    Span tunnel{};int call=-1,run=-1,line=-1;uint32_t date=0,phaseIn=Horizon;
};
enum Reason {Acquisition,Uncertain,Age,Call,Surprise,Bore,Retry};
struct Plan {
    uint32_t gps=0,ink=0;Reason why=Acquisition;
    uint32_t review(const Scene& s,bool listening)const{
        if(listening)return std::min(ink,750u);
        // Keep the call lead and update the two-minute trajectory preview
        // independently of the visible map. Power checks can wake us sooner.
        uint32_t check=std::min(gps,ink);
        if(s.model){
            check=std::min(check,60000u);
            if(s.phaseIn>20000)check=std::min(check,s.phaseIn-20000);
        }
        return check;
    }
};
struct Ink {
    uint32_t at=0,interval=SnapshotMs;
    bool set=false,located=false;
    void stamp(uint32_t now,const Scene& s){at=now;set=true;located|=s.visible;}
    uint32_t due(uint32_t now,const Scene& s)const{
        // Show the first position promptly. Later changes accumulate until
        // the next snapshot, even when the signal flickers or the clock steps.
        if(!set || (!located && s.visible))return 0;
        return left(interval,now-at);
    }
};
// Earliest plausible exit: use the front of the uncertainty band and a fast running speed.
// A real recent fix inside the same bore overrides the reception prior.
inline uint32_t shelter(const Scene& s,float spread){
    if(!s.model || !s.trusted || !s.tunnel.bore || (s.dir!=1 && s.dir!=-1) || !std::isfinite(spread) || spread<0)return 0;
    float band=std::max(80.f,2*spread);
    if(s.chain-band<=s.tunnel.lo || s.chain+band>=s.tunnel.hi)return 0;
    float metres=(s.dir>0?s.tunnel.hi-s.chain:s.chain-s.tunnel.lo)-band;
    float fast=std::max(22.f,s.mps+2*std::max(3.f,s.speedSigma));
    return ms(metres/fast-8); // start listening before the first plausible portal
}
// A phone search has a much longer cooldown than a local receiver retry.
// Allow time to establish Bluetooth just before the expected exit. Use
// the direction of travel so a broad band at the entrance cannot trigger it.
inline bool phoneOpening(const Scene& s){
    if(!s.model || !s.trusted || !s.tunnel.bore || s.open || s.goodSky)return true;
    if(s.platform || !(s.mps>0) || (s.dir!=1 && s.dir!=-1))return false;
    float remaining=s.dir>0?s.tunnel.hi-s.chain:s.chain-s.tunnel.lo;
    constexpr float connectSeconds=6,earlySeconds=4;
    return remaining<=connectSeconds*s.mps+std::min(earlySeconds*s.mps,std::max(0.f,s.sigma));
}
// Sample the frozen timetable trajectory. Bisect the next call or phase change to within one second.
template<class Preview> uint32_t phaseDue(int call,bool platform,Preview predict){
    uint32_t last=0;
    for(uint32_t t:{5000u,15000u,30000u,60000u,120000u}){
        auto f=predict(t);if(!f.ok)return Horizon;
        if(f.next!=call || f.platform!=platform){uint32_t hi=t;
            while(hi-last>1000){auto mid=(last+hi)/2;auto p=predict(mid);
                if(!p.ok || p.next!=call || p.platform!=platform)hi=mid;else last=mid;}
            return hi;
        }last=t;
    }return Horizon;
}
// Read the actual phase, tunnel and next transition from the same
// service clock as the marker. Trust requires a measured route anchor.
template<class Map,class Bank,class Table,class Ride,class Anchor>
void route(Scene& s,uint32_t now,bool resolved,const Map& map,Bank& bank,const Table& tt,Ride& ride,const Anchor& anchor){
    s.trusted=resolved && ride.reference().run>=0 && !s.station && anchor.fix.utc && std::isfinite(anchor.sigma);
    auto span=map.at(s.line,s.chain);s.tunnel={span.lo,span.hi,span.kind==Map::Bore};
    s.open=span.kind==Map::Open && s.chain-2*s.sigma>=span.lo && s.chain+2*s.sigma<span.hi;
    s.phaseIn=phaseDue(s.call,s.platform,[&](uint32_t dt){return bank.ahead(tt,ride,anchor,now,dt);});
}
struct Policy {
    Ink ink;float shock=0;bool measured=false,attempt=false,tried=false,got=false,missedBore=false,timedStart=false;int missedLine=-2;
    uint32_t fixAt=0,shockAt=0,began=0,ended=0,lastEpoch=0,streakAt=0,attemptFixes=0,streak=0,misses=0;
    float fixSigma=60,fixChain=-1,streakInfo=0;int fixLine=-2;uint32_t firstMs=0,leadMs=0;
    bool weakRetry=false,assisted=false;uint32_t weakSince=0,checkedAt=0;
    void begin(uint32_t now,bool powered=true){attempt=true;timedStart=powered;began=now;got=weakRetry=assisted=false;firstMs=attemptFixes=streak=0;streakInfo=0;}
    // The conflict is diagnostic evidence for a new check, never a second
    // update of the position. Several correlated fixes cannot multiply it.
    float surpriseLevel(uint32_t now)const{
        return shock>0?shock*expf(-float(now-shockAt)/120000.f):0;
    }
    void note(uint32_t t,float value){
        if(!std::isfinite(value) || (shock>0 && int32_t(t-shockAt)<0))return;
        float old=surpriseLevel(t);
        shock=std::max(value,old*expf(-float(t-shockAt)/30000.f));
        shockAt=t;
    }
    void observe(uint32_t t,float sigma,int line,float chain,float surprise,bool local=true){
        note(t,surprise);
        if(!std::isfinite(sigma) || sigma<=0 || (measured && int32_t(t-fixAt)<=0))return;
        measured=true;fixAt=t;fixSigma=sigma;fixLine=line;fixChain=chain;
        // A phone position updates the estimate, but says nothing about
        // the acquisition time or successive fixes of the local receiver.
        if(!local){assisted=attempt && sigma<=25;return;}
        if(attempt && int32_t(t-began)>=0){
            if(!got){firstMs=t-began;if(timedStart){auto v=std::clamp(firstMs,2000u,90000u);leadMs=leadMs?(3*leadMs+v)/4:v;}}
            if(!got || t-lastEpoch>3500){streakAt=t;streak=0;streakInfo=0;}
            // Broad fixes still update motion. Accumulate their fractional
            // value before ending this receiver window.
            streakInfo+=2500.f/(2500.f+sigma*sigma);
            got=true;lastEpoch=t;++streak;++attemptFixes;}
    }
    bool surprising(uint32_t now)const{return surpriseLevel(now)>.47f;}
    enum Outcome {Listening,Useful,Miss};
    Outcome outcome(uint32_t now,const Scene& s){
        const uint32_t age=now-began;
        if(assisted && s.model && s.trusted && !s.station && !s.platform && !surprising(now))return Useful;
        uint32_t evidence=s.platform || s.station || surprising(now)?20000u:2000u;
        // The real picker needs a 20 s, 400 m moving trace. Give an unresolved service a chance to establish it.
        if(!s.model || !s.trusted)evidence=std::max(evidence,s.mps>3?ms(std::clamp(420.f/s.mps,22.f,48.f)):20000u);
        if(streak>=3 && streakInfo>=2 && now-lastEpoch<=3500 && age>=8000 && lastEpoch-streakAt>=evidence)return Useful;
        // After a miss, use a short probe only while the live reports stay weak.
        // A gap, improving reception or a real fix restores the full acquisition window.
        // In a known tunnel the portal deadline below takes precedence.
        bool bore=s.model && s.trusted && s.tunnel.bore;
        if(misses && !bore && !got && s.weakSky && !s.goodSky && !surprising(now)){
            if(!weakRetry || now-checkedAt>3000)weakSince=now;
            weakRetry=true;checkedAt=now;
            if(now-weakSince>=24000)return Miss;
        }else weakRetry=false;
        // Give a cold receiver and a receiver with useful sky time to finish a solution.
        uint32_t budget=(!measured || now-fixAt>900000)?120000:60000;
        budget=std::max(budget,2*leadMs);
        if(!got && s.weakSky && !surprising(now) && shelter(s,s.sigma)>16000)budget=24000;
        if(s.goodSky || (got && now-lastEpoch<=5000))budget=std::max(budget,150000u);
        return age>=budget?Miss:Listening;
    }
    void finish(uint32_t now,Outcome result,const Scene& s){attempt=false;tried=true;ended=now;misses=result==Useful?0:std::min(4u,misses+1);
        missedBore=misses && s.model && s.trusted && s.tunnel.bore;missedLine=s.line;}
    Plan plan(uint32_t now,const Scene& s)const{
        Plan p;p.ink=ink.due(now,s);uint32_t age=now-fixAt;
        float rate=s.model && std::isfinite(s.speedSigma)?std::max(1.f,s.speedSigma):4+.18f*std::max(0.f,s.mps);
        float spread=s.model && std::isfinite(s.sigma)?s.sigma:std::hypot(fixSigma,age*.001f*rate);
        if(measured){float budget=std::clamp(s.mpp*8,120.f,600.f);
            p.gps=left(s.trusted && s.model?180000u:s.model?75000u:45000u,age);p.why=Age;
            auto info=ms((budget-spread)/rate);if(info<p.gps){p.gps=info;p.why=Uncertain;}
            if(s.station || s.platform || s.phaseIn<=20000){auto d=left(22000,age);if(d<=p.gps){p.gps=d;p.why=Call;}}
            if(surprising(now)){p.gps=std::min(p.gps,left(14000,age));p.why=Surprise;}
            p.gps=std::max(left(p.gps,leadMs),left(12000,age)); // separate good windows even with a broad train posterior
        }
        if(misses && !(missedBore && s.line==missedLine && s.model && s.trusted && s.open)){auto wait=left(30000u<<(misses-1),now-ended);if(wait>p.gps){p.gps=wait;p.why=Retry;}}
        bool heardInside=measured && age<90000 && s.line==fixLine && fixChain>s.tunnel.lo && fixChain<s.tunnel.hi;
        if(measured && !heardInside && !surprising(now)){
            auto later=shelter(s,spread);if(later>p.gps){p.gps=later;p.why=Bore;}}
        // A mistaken train, tunnel, or failed antenna must not suppress all probes.
        if(tried || measured)p.gps=std::min(p.gps,left(Horizon,tried && measured?std::min(age,now-ended):tried?now-ended:age));
        return p;
    }
};
}
