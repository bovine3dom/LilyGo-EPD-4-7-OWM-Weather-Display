// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "station_still.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ridebook {
// No timetable input. Call fix() once per real receiver epoch, never for a predicted marker.
// A station is a measured passenger place ID. Zero means outside or uncertain.
struct Visit {
    uint32_t station=0;
    uint64_t first_ms=0, last_ms=0; // elapsed since start, including gaps
    bool arrival_seen=false, departure_seen=false;
    uint64_t observed_ms() const { return last_ms-first_ms; }
};
class RideMeter {
public:
    static constexpr unsigned Slots=48, Bins=251, MaxGap=3500;
    std::array<Visit,Slots> visits{};
    unsigned visit_count=0, excess_visits=0;
    uint64_t elapsed_ms=0, observed_ms=0, moving_ms=0, visit_ms=0;
    explicit RideMeter(uint32_t now=0):last_tick(now){}
    uint64_t missing_ms() const {return elapsed_ms-observed_ms;}
    // The flight recorder asks before it adds the next sample to the meter.
    bool checking_departure(float kmh) const {return confirmed && (motion.pending || kmh>=5);}
    bool current_stop(Visit& out) const {
        if(!confirmed)return false;
        out=active;out.last_ms=last_still;return true; // last measured fix; no ticking through a gap
    }
    // Lower bound of the 2 km/h bin for the time-weighted, moving-speed quantile.
    int moving_quantile(unsigned percent) const {
        if(!moving_ms || !percent || percent>100)return -1;
        uint64_t target=(moving_ms*percent+99)/100, sum=0;
        for(unsigned i=0;i<Bins;++i)if((sum+=hist[i])>=target)return 2*i;
        return -1;
    }
    void fix(uint32_t now,float kmh,uint32_t station,Visit* closed=nullptr,const StationEvidence* evidence=nullptr){
        if(int32_t(now-last_tick)<0 || (sampled && now==last_tick))return;
        auto dt=now-last_tick;last_tick=now;elapsed_ms+=dt;
        bool good=std::isfinite(kmh) && kmh>=0 && kmh<=500;
        bool observed=good || (evidence && evidence->located);
        unsigned gap=evidence?StationEvidence::MaxGap:MaxGap;
        if(prev_observed && observed && dt<=gap)observed_ms+=dt;
        else{finish(last_still,false,closed);recent_motion=false;motion={};}
        // Position-only epochs leave the last Doppler sample intact. Only two measured
        // endpoints within MaxGap can add moving time or weight to a speed bin.
        uint32_t speedDt=now-speed_tick;
        if(good){
            if(prev_good && speedDt<=MaxGap){
                float v=(prev_speed+kmh)*.5f;
                if(v>=5){moving_ms+=speedDt;hist[std::min<unsigned>(Bins-1,unsigned(v/2))]+=speedDt;}
            }
            prev_good=true;prev_speed=kmh;speed_tick=now;
        }else if(!observed || speedDt>MaxGap)prev_good=false;
        sampled=true;prev_observed=observed;
        if(!observed)return;
        any_good=true;
        bool settled=evidence && evidence->settled, moving=good && kmh>=5;
        motion.observe(now,good?kmh:NAN,evidence,gap,confirmed);
        if(station && ((good && kmh<=2) || settled)){
            if(active.station!=station){
                finish(last_still,false,closed);
                auto first=elapsed_ms-(settled?std::min<uint64_t>(elapsed_ms-last_end,evidence->span):0);
                active={station,first,first,recent_motion && first>=last_motion && first-last_motion<=20000,false};
            }
            // A single speed spike or uncertain fix can precede another good stationary sample.
            last_still=elapsed_ms;++still_samples;
            auto span=last_still-active.first_ms;
            confirmed=confirmed || settled || (still_samples>=3 && span>=8000 &&
                (!needs_cluster || (evidence && evidence->span>=span)));
            if(confirmed)recent_motion=false;
        }else if(active.station){
            if(confirmed && motion.pending){
                // Keep the first moving time through a short position-only interval.
                auto first=elapsed_ms-uint32_t(now-motion.first);
                if(first<last_still || first-last_still>gap)finish(last_still,false,closed);
                else if(moving && motion.proven)finish(first,true,closed);
            }else{
                auto since=elapsed_ms-last_still;
                // Keep the candidate while the same raw position window builds evidence.
                // Its displayed dwell stays at the last supported instant.
                bool pending=evidence && !moving && station==active.station &&
                    (since<=StationEvidence::Settle+gap && evidence->span>=since);
                if(pending && !confirmed)needs_cluster=true;
                if(!pending && (!confirmed || moving || station!=active.station || since>gap))finish(last_still,false,closed);
            }
        }
        if(moving && motion.proven){recent_motion=true;last_motion=elapsed_ms;}
    }
    // End the observed interval at its last measured sample. Account for sleep and reception gaps separately.
    void gap(uint32_t now){
        if(int32_t(now-last_tick)<0)return;
        elapsed_ms+=now-last_tick;last_tick=now;finish(last_still,false);motion={};
        sampled=prev_observed=prev_good=recent_motion=false;
    }
    void resume(uint32_t now,uint64_t skipped){
        elapsed_ms+=skipped;last_tick=now;motion={};sampled=prev_observed=prev_good=recent_motion=false;
    }
    // A rider can start a journey on foot before any receiver fix.
    // The leg boundary makes the journal worth saving by itself.
    void markConnection(){any_good=true;}
    // Finalize a copy. A failed archive leaves both the readings and the open stop intact.
    template<class Archive> bool new_trip(uint32_t now,Archive archive){
        if(int32_t(now-last_tick)<0)return false;
        if(any_good){RideMeter end=*this;end.elapsed_ms+=now-last_tick;end.finish(end.last_still,false);
            if(!archive(end))return false;}
        *this=RideMeter(now);return true;
    }
private:
    std::array<uint64_t,Bins> hist{};
    uint32_t last_tick,speed_tick=0;
    uint64_t last_still=0,last_motion=0,last_end=0;
    StationMotion motion{};
    Visit active{};unsigned still_samples=0;
    bool confirmed=false,needs_cluster=false,recent_motion=false,sampled=false,prev_good=false,prev_observed=false,any_good=false;
    float prev_speed=0;
    void finish(uint64_t until,bool departed,Visit* closed=nullptr){
        if(active.station && confirmed){
            active.last_ms=last_end=until;active.departure_seen=departed;visit_ms+=active.observed_ms();
            if(closed)*closed=active;
            if(visit_count<Slots)visits[visit_count++]=active;else ++excess_visits;
        }
        active={};still_samples=0;confirmed=needs_cluster=false;
    }
};
}
