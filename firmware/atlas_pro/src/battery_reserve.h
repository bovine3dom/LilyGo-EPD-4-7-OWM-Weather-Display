// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../common/h752_charge.h"
#include "menu_nav.h"

namespace badge {
struct BatteryReserve {
    static constexpr int Enter=15,Rearm=18,Critical=5;
    static constexpr uint32_t RetryMs=120000;
    enum Action {Stay,SavePower,Restore,Shutdown};
    View previous=View::Terrain;
    bool used=false,automatic=false,retrying=false;
    uint32_t failedAt=0;

    static bool critical(const h752::Sample& s,bool tripped){
        return !tripped && h752::batteryPercent(s)>=0 && s.soc<=Critical;
    }
    void defer(uint32_t now){retrying=true;failedAt=now;}
    bool waiting(uint32_t now)const{return retrying && now-failedAt<RetryMs;}
    bool wakeForPower(uint32_t now,const h752::Sample& s,bool tripped)const{
        if(critical(s,tripped))return !waiting(now);
        // Keep ordinary BOOT sleep across a cable change. During recovery
        // wake on USB or a recovered gauge so the open ride can continue.
        return retrying && (h752::supply(s)==h752::Supply::Usb || h752::batteryPercent(s)>Critical);
    }
    Action poll(uint32_t now,const h752::Sample& s,bool tripped,View view,View lastMap,bool idle,bool demo){
        int level=tripped?-1:h752::batteryPercent(s);
        if(view!=View::Endurance)automatic=false;
        if(h752::supply(s)==h752::Supply::Usb || level>=Rearm){
            bool restore=automatic;used=automatic=retrying=false;
            return restore?Restore:Stay;
        }
        if(level<0)return Stay;
        if(level<=Critical)return waiting(now)?Stay:Shutdown;
        retrying=false;
        if(used || level>Enter)return Stay;
        // A BOOT exit overrides this crossing. The 5% check always runs.
        if(view==View::Endurance && !demo){used=true;return Stay;}
        if(!idle)return Stay;
        if(view==View::Endurance){used=true;return SavePower;} // leave the replay preview
        previous=lastMap==View::Endurance?View::Terrain:lastMap;
        used=automatic=true;
        return SavePower;
    }
};
}
