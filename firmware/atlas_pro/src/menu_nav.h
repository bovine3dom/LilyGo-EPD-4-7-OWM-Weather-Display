// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <cstdint>
namespace badge {
enum class View {Rail,Overview,Terrain,Trip,Trains,History,Confirm,Menu,Sources,Power,BatteryTest,Endurance,Board,Alight,Departures,SetClock,Evidence};
enum class Choice {Rail,Overview,Terrain,Endurance,Trip,Trains,History,Reset,Replay,BatteryTest,Sources,Power,Evidence,Dim,Bright,Count};
enum class Act {None,TestNext,TestSelect,Save,ListTrains,PickTrain,Dim,Bright,PowerOff,ToggleReplay,ToggleDensity};
enum class Notice {None,Saved,Empty,Failed};
inline bool mapView(View v){return v==View::Rail || v==View::Terrain || v==View::Overview || v==View::Endurance;}
struct Navigation {
    View view=View::Rail,lastMap=View::Rail;Choice focus=Choice::Rail;Notice notice=Notice::None;
    unsigned sheet=0;uint32_t confirmAt=0;static constexpr uint32_t Hold=650,Expire=15000;
    void enter(View v){view=v;if(mapView(v))lastMap=v;notice=Notice::None;sheet=0;}
    void home(){
        if(view==View::Menu){enter(lastMap);return;}
        focus=lastMap==View::Endurance?Choice::Endurance:lastMap==View::Terrain?Choice::Terrain:lastMap==View::Overview?Choice::Overview:Choice::Rail;
        enter(View::Menu);
    }
    bool timeout(uint32_t now){
        if(view!=View::Confirm || now-confirmAt<Expire)return false;
        enter(View::Menu);focus=Choice::Trip;return true;
    }
    Act release(uint32_t duration,uint32_t now){
        if(timeout(now))return Act::None;
        if(view==View::BatteryTest)return duration>=Hold?Act::TestSelect:Act::TestNext;
        if(view==View::Evidence){
            if(duration>=Hold){enter(lastMap);return Act::ToggleDensity;}
            enter(View::Menu);focus=Choice::Evidence;return Act::None;
        }
        if(view==View::Power){
            if(duration>=Hold)return Act::PowerOff;
            enter(View::Menu);focus=Choice::Power;return Act::None;
        }
        if(view==View::Confirm){
            if(duration>=Hold)return Act::Save;
            enter(View::Menu);focus=Choice::Trip;return Act::None;
        }
        if(view==View::Trains){if(duration>=Hold)return Act::PickTrain;++sheet;return Act::None;}
        if((view==View::History && duration<Hold) || (view==View::Trip && duration>=Hold)){++sheet;return Act::None;}
        if(view!=View::Menu){
            switch(view){
                case View::Rail:focus=Choice::Rail;break;case View::Overview:focus=Choice::Overview;break;
                case View::Endurance:focus=Choice::Endurance;break;case View::Terrain:focus=Choice::Terrain;break;case View::Trip:focus=Choice::Trip;break;
                case View::History:focus=Choice::History;break;case View::Sources:focus=Choice::Sources;break;
                default:break;
            }
            enter(View::Menu);return Act::None;
        }
        if(duration<Hold){focus=Choice((unsigned(focus)+1)%unsigned(Choice::Count));return Act::None;}
        switch(focus){
            case Choice::Rail:enter(View::Rail);break;case Choice::Overview:enter(View::Overview);break;
            case Choice::Endurance:enter(View::Endurance);break;case Choice::Terrain:enter(View::Terrain);break;case Choice::Replay:enter(lastMap);return Act::ToggleReplay;case Choice::Trip:enter(View::Trip);break;
            case Choice::Trains:enter(View::Trains);return Act::ListTrains;
            case Choice::History:enter(View::History);break;
            case Choice::Reset:enter(View::Confirm);confirmAt=now;break;
            case Choice::BatteryTest:enter(View::BatteryTest);break;
            case Choice::Evidence:enter(View::Evidence);break;
            case Choice::Sources:enter(View::Sources);break;case Choice::Power:enter(View::Power);break;
            case Choice::Dim:return Act::Dim;case Choice::Bright:return Act::Bright;
            default:break;
        }
        return Act::None;
    }
    void saved(bool ok,bool hadRide){enter(View::Trip);focus=Choice::Trip;notice=ok?(hadRide?Notice::Saved:Notice::Empty):Notice::Failed;}
};
}
