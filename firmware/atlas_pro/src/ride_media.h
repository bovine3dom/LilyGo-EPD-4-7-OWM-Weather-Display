// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "raw_flight.h"
namespace badge {
// A power-down estimate is output, never a new receiver observation. Follow it
// with the same portable, CRC-protected trip summary that History uses.
struct RideCheckpoint {
    static constexpr uint8_t Pose=22,Summary=23;
    uint8_t bytes[ridebook::MaxRecord]{};unsigned size=0;
    bool capture(const ridebook::RideMeter& end,ridebook::Identity id){
        size=ridebook::encode_record(bytes,sizeof(bytes),end,id);
        return size && ridebook::valid_record(bytes,size);
    }
    unsigned parts()const{return (size+RawFlight::Width-1)/RawFlight::Width;}
    FlightRow part(const FlightRow& pose,unsigned i)const{
        FlightRow r;r.boot=pose.boot;r.ms=pose.ms;r.utc=pose.utc;r.view=pose.view;r.kind=Summary;
        r.sigma=i;r.groups=parts();r.listed=std::min(size-i*RawFlight::Width,RawFlight::Width);
        auto dst=reinterpret_cast<uint8_t*>(&r)+RawFlight::Start;
        memset(dst,0,RawFlight::Width);memcpy(dst,bytes+i*RawFlight::Width,r.listed);return r;
    }
};
// Single producer on the application task. Card I/O runs between updates. Keep the flash header as the recording opt-in.
template<class Flash,class Card> class RideMedia {
    Flash& flash;Card& card;FlightRow* buf=nullptr;bool copy[FlightRow::BatchRows]{};
    bool armed=false,cooling=false,good=false,unmirrored=false,waiting=false;
    uint32_t retry=0,lastSync=0;
    bool onCard()const{return armed && buf && !cooling;}
    bool toFlash(const FlightRow& r){return flash.room(1,(r.kind==10 || r.kind==15 || r.kind==16 || r.kind==18 || r.kind==20 ||
        r.kind==FlightRow::Codes || r.kind==FlightRow::Channel)?RawFlight::Reserve:0) && flash.add(r);}
public:
    static constexpr unsigned Slots=FlightRow::BatchRows,FlushRows=192,FlashSpare=24000;
    // The survey reserve stays available even one row before the normal
    // write threshold, with a full 512-point distribution in flight.
    static constexpr unsigned ForecastRoom=Slots-FlushRows-RawFlight::RoundRoom;
    unsigned deferred=0,peak=0,discardedAudit=0;
    static constexpr uint32_t MirroredMs=120000,BufferedMs=60000;
    unsigned pending=0,synced=0,localOnly=0,errors=0,lost=0,discardedForecasts=0;uint32_t boot=0;
    RideMedia(Flash& f,Card& c):flash(f),card(c){}
    void start(uint32_t id,FlightRow* buffer,bool permission){boot=id;buf=buffer;armed=permission;}
    void permit(bool yes){if(yes)armed=true;}
    bool recording()const{return armed;}
    bool room(unsigned n=1,unsigned reserve=0)const{return armed && (flash.room(n,reserve) || (onCard() && n<=Slots-pending));}
    const char* state()const{return !armed?"unarmed":!buf?"flash-only":cooling?"flash-fallback":good?"recording":"checking";}
    bool add(FlightRow r){if(!armed)return false;
        if(!onCard() || pending==Slots){bool ok=toFlash(r);if(ok)++localOnly;else ++lost;return ok;}
        // Mirror new rows until the internal store reaches its reserve. A card fault can then use that reserve.
        copy[pending]=(!good || flash.room(1,FlashSpare)) && toFlash(r);
        unmirrored|=!copy[pending];
        r.crc=ridebook::record_crc((const uint8_t*)&r,offsetof(FlightRow,crc));buf[pending++]=r;return true;
    }
    // Derived forecasts use the unused tail of the SD queue. Commit the
    // entire group at once and leave space for a full receiver survey.
    bool verified()const{return good && onCard();}
    bool detailed()const{return verified() && pending<FlushRows;}
    bool extraRoom(unsigned n=1)const{
        return good && onCard() && n<=Slots-pending && Slots-pending-n>=RawFlight::RoundRoom;
    }
    // Diagnostics drain only below the ordinary write threshold. Keep
    // both the forecast and receiver reserves available through row 192.
    bool diagnostic(FlightRow r){
        if(!detailed() || r.boot!=boot || !r.audit())return false;
        r.crc=ridebook::record_crc((const uint8_t*)&r,offsetof(FlightRow,crc));
        copy[pending]=false;buf[pending++]=r;unmirrored=true;return true;
    }
    template<class Build> bool forecast(unsigned limit,Build build){
        if(!extraRoom() || limit>Slots-pending)return false;
        unsigned n=build(buf+pending);
        if(!n || n>limit || !extraRoom(n))return false;
        for(unsigned i=0;i<n;++i){
            auto& r=buf[pending+i];
            if(r.boot!=boot || r.kind!=(i?FlightRow::Points:FlightRow::Forecast))return false;
            r.crc=ridebook::record_crc((const uint8_t*)&r,offsetof(FlightRow,crc));
            copy[pending+i]=false;
        }
        pending+=n;unmirrored=true;return true;
    }
    void fallback(){
        // If both stores are full, keep the only copy in RAM for the next
        // card attempt. A later successful commit preserves the original CRC.
        unsigned keep=0;
        for(unsigned i=0;i<pending;++i){
            // The flash reserve belongs to observations and recovery records.
            if(buf[i].derived()){
                discardedForecasts+=buf[i].kind==FlightRow::Forecast;
                discardedAudit+=buf[i].audit();
                continue;
            }
            if(copy[i] || toFlash(buf[i]))++localOnly;
            else{buf[keep]=buf[i];copy[keep++]=false;}
        }
        pending=keep;unmirrored=keep!=0;
    }
    // Return 1 after the first good write or recovery, -1 on failure. Retry using a new file.
    int tick(uint32_t now,bool safe,bool force=false){
        if(!armed || !buf)return 0;
        peak=std::max(peak,pending);
        // Count a delayed batch once, even when the bus stays busy for many frames.
        uint32_t period=!good?3000u:unmirrored?BufferedMs:MirroredMs;
        bool due=pending && (force || pending>=FlushRows || now-lastSync>=period);
        if(!safe){
            if(force){fallback();waiting=false;}
            else if(due && !waiting && !cooling){++deferred;waiting=true;}
            return 0;
        }
        if(cooling){if(int32_t(now-retry)<0)return 0;cooling=false;}
        if(!due)return 0;
        waiting=false;lastSync=now;
        if(!card.commit(boot,buf,pending)){++errors;good=false;cooling=true;retry=now+120000;fallback();return -1;}
        synced+=pending;pending=0;unmirrored=false;bool first=!good;good=true;return first?1:0;
    }
    // One final card attempt even during the ordinary two-minute cooldown.
    // Keep the pose and its summary in a single verified batch.
    bool checkpoint(uint32_t now,bool safe,const FlightRow& pose,const RideCheckpoint& ride){
        if(!armed || pose.boot!=boot || pose.kind!=RideCheckpoint::Pose)return false;
        unsigned n=1+ride.parts();
        if((cooling && pending) || pending+n>Slots){
            if(safe)cooling=false;
            tick(now,safe,true);
            if(pending)return false;
        }
        if(safe)cooling=false;
        if(!room(n) || !add(pose))return false;
        for(unsigned i=0;i<ride.parts();++i)if(!add(ride.part(pose,i)))return false;
        tick(now,safe,true);
        return !pending;
    }
};
}
