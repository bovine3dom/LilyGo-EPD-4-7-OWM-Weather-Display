// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "journey_window.h"
#include "provider_location.h"
#include "range_record.h"
#include "phone_survey.h"
#include "phone_rolling.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace badge::history {
// Sanitize at the recorder boundary. Never copy a predicted position,
// snapped chainage, service guess or posterior into the replay queue.
struct Input {
    enum Kind {Fix, Radio, Rider, Wake, Clock, Directions, Provider, Channel, Survey, Rolling, Kinds} kind;
    uint32_t when=0,utc=0,age=0,tod=0;
    int32_t x=0,y=0;
    int16_t speed=-1,course=-1;
    field::MotionQuality uncertainty{};
    uint8_t flags=0,sigma=0;
    float phoneRadius=0; // with original Android E7 coordinates in x/y
    ProviderLocation provider;
    phone::RangePiece channel;
    phone::SurveyPart survey;
    phone::RollingBatch rolling;
    struct Reception {uint8_t systems=0,listed=0,glo=0;int8_t signal=-1,good=-1,quality=-1,used=-1;} rf;
    struct Channels {
        uint32_t words[39]{};
        unsigned n=0;
        template<class Ray> void each(Ray emit)const{
            for(unsigned i=0;i<n;++i){
                auto v=words[i];unsigned az=(v>>8)&511,el=(v>>17)&127,cn=(v>>24)&127;
                if((v&255) && az<=360 && el && el<=90 && (cn<=99 || cn==127))emit(az,el,cn==127?0:cn);
            }
        }
    } channels;
    struct Selection {
        uint32_t run=0,day=0,sequence=UINT32_MAX;
        int32_t relation=0,call=0,lower=0,until=0;
        int16_t delay=0,centre=0,left=0;
        int8_t table=-1;
        uint32_t edition=0;
    } choice;
};
class Inputs {
    uint32_t delivery=0,phoneStamp=0,phoneMs=0;
    bool historical=false,dated=false;
    Input::Channels channels;
    phone::RangeRecord::Decoder ranges;
    uint32_t skyBoot=0,skyTime=0;
    unsigned nextPart=0;
    bool fragment(const FlightRow& r,Input& e){
        if(!r.sigma){skyBoot=r.boot;skyTime=r.ms;channels.n=r.listed;nextPart=0;}
        if(r.flags!=1 || !r.listed || r.listed>39 || r.groups!=(r.listed+12)/13 || r.sigma>=r.groups ||
            r.ms!=skyTime || r.boot!=skyBoot || channels.n!=r.listed || r.sigma!=nextPart){
            nextPart=0;return false;
        }
        unsigned first=13*nextPart;
        memcpy(channels.words+first,reinterpret_cast<const uint8_t*>(&r)+16,4*std::min(13u,channels.n-first));
        if(++nextPart!=r.groups)return false;
        e.kind=Input::Directions;e.channels=channels;e.tod=skyTime;
        return true;
    }
    int32_t lon=0,lat=0;float radius=0;
public:
    bool read(const FlightRow& r,Input& e){
        e={};e.when=r.ms;e.utc=r.utc;
        switch(r.kind){
        case FlightRow::Rolling:
            if(!e.rolling.decode(r))return false;
            e.kind=Input::Rolling;e.utc=0;break;
        case FlightRow::PhoneSky:
            if(!e.survey.decode(r))return false;
            e.kind=Input::Survey;e.utc=0;break;
        case FlightRow::Codes:
        case FlightRow::Channel:
            if(!ranges.take(r,e.channel))return false;
            e.kind=Input::Channel;e.utc=0;break;
        case FlightRow::Provider:
            if(!e.provider.decode(r))return false;
            e.kind=Input::Provider;e.utc=0;break;
        case 16:
            if(!fragment(r,e))return false;
            break;
        case 19:
            // A cached result is recorded at receipt. Its type 1 companion
            // carries measurement time, Doppler and bearing. Deliver once.
            phoneStamp=0;
            if((r.flags&24)==24){
                phoneStamp=r.utc;phoneMs=r.ms;historical=(r.flags&3)==3;
                lon=r.x;lat=r.y;memcpy(&radius,&r.prior,sizeof(radius));
            }
            if(!r.utc || (r.flags&3)==3 || r.age==UINT32_MAX)return false;
            e.kind=Input::Clock;e.utc+=(uint64_t(r.age)+uint32_t(r.chain)%1000)/1000;break;
        case 1:
            if(r.x==INT32_MIN || r.y==INT32_MIN)return false;
            e.kind=Input::Fix;e.flags=r.flags&64;e.tod=r.tod;e.uncertainty=r.motionQuality();
            e.x=r.x;e.y=r.y;e.speed=r.speed;e.course=r.course;e.sigma=r.sigma;
            if(e.flags && r.utc && r.utc==phoneStamp){
                e.when=phoneMs;if(historical)e.flags|=1;phoneStamp=0;
                if(std::isfinite(radius) && radius>0 && lon>=-1800000000 && lon<=1800000000 &&
                   lat>=-900000000 && lat<=900000000){e.x=lon;e.y=lat;e.phoneRadius=radius;}
            }
            break;
        case 2:
            // Re-evaluate the measured report. Bit 4 says what the old
            // model did with it, which is not an input.
            e.kind=Input::Radio;
            e.rf={r.groups,r.listed,uint8_t(r.tod==UINT32_MAX?0:r.tod>>8),r.signal,r.good,r.quality,r.used};break;
        case 4:
            e.kind=Input::Rider;e.flags=r.flags&(1|16|32|64);e.age=r.age;
            if(!e.flags)return false;
            if(e.flags&1)e.choice={r.station,r.date,r.tod,r.chain,r.x,r.y,r.prior,r.delay,r.speed,r.planned,int8_t(-3-r.line),
                                 uint32_t(uint16_t(r.course))<<16 | r.spread};
            break;
        case 13:e.kind=Input::Wake;e.age=r.age;break;
        default:return false;
        }
        if(dated && int32_t(e.when-delivery)<0)e.when=delivery;
        dated=true;delivery=e.when;
        if(e.kind==Input::Fix)e.age=e.when-r.ms;
        return true;
    }
};
// Time for the simulated receiver. Panel waveforms, button debounce, SD
// timeouts, the wall clock and USB stay on physical time. Backpressure
// slows playback rather than skipping observations to catch up.
struct Timeline {
    static constexpr unsigned speeds[]={1,5,30,120,600};
    enum Skip {None,NextTrain,NextFix} skip=None;
    unsigned rate=2;
    uint32_t tick=0,last=0,target=0,datedAt=0,stamp=0;
    uint32_t firstTick=0,lastTick=0,openingAt=0,leadTick=0;
    bool started=false,paused=false,finished=false,error=false,trimmed=false,priming=false;
    void window(const Window& w){
        trimmed=priming=w.valid();firstTick=w.from.tick;lastTick=w.to.tick;
    }
    uint32_t utc()const{return stamp?stamp+(tick-datedAt)/1000:0;}
    void start(uint32_t now,uint32_t first){tick=target=leadTick=first;last=openingAt=now;started=true;}
    bool catchingUp()const{return (priming || skip!=None) && !paused && !finished && !error;}
    bool showOpening(uint32_t now)const{return started && priming && !finished && !error && now-openingAt>=800;}
    unsigned progress()const{
        if(!started || int32_t(firstTick-leadTick)<=0)return 0;
        return std::min(99u,unsigned(uint64_t(tick-leadTick)*100/(firstTick-leadTick)));
    }
    void advance(uint32_t now,bool busy){
        if(!busy && !paused && !finished && !error && !priming)target+=(now-last)*speeds[rate];
        last=now;
    }
    bool due(const Input& e){
        if(paused || finished || error)return false;
        // Run the same estimator through pre-departure history, behind
        // the loading indicator. Stop exactly at the first public frame.
        if(priming){
            if(int32_t(e.when-firstTick)>0){
                priming=false;tick=target=firstTick;return false;
            }
            target=e.when;
        }else if(skip!=None){
            target=e.when;
            if((skip==NextTrain && e.kind==Input::Rider && (e.flags&1)) ||
               (skip==NextFix && e.kind==Input::Fix))skip=None;
        }
        // The badge was asleep for this interval. Fast forward through just
        // that recorded absence, preserving the age of all prior evidence.
        if(e.kind==Input::Wake && e.age<INT32_MAX && int32_t(target-(e.when-e.age))>=0 && int32_t(e.when-target)>0)
            target=e.when;
        // The next input can be an hour after arrival. A seek or a sleep
        // jump must stop at the bound without reading that input into fusion.
        if(trimmed && int32_t(e.when-lastTick)>0 && int32_t(target-lastTick)>=0){
            tick=target=lastTick;finished=true;skip=None;return false;
        }
        if(int32_t(target-e.when)<0){tick=target;return false;}
        tick=e.when;
        if(e.utc && e.kind!=Input::Directions && (e.kind!=Input::Fix || !stamp || !e.flags)){
            stamp=e.utc+(e.kind==Input::Fix?e.age/1000:0);datedAt=tick;
        }
        return true;
    }
};
}
