// SPDX-License-Identifier: GPL-3.0-only
#ifdef H752_RAIL_BOOK
#include <Arduino.h>
#include <Wire.h>
#include <EPD_Painter_1bit.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>
#include <esp_timer.h>
#include <esp_ota_ops.h>
#include <soc/esp32s3/spiram.h>
#include <soc/usb_serial_jtag_reg.h>
#include <new>
#include "font_check.h"
#include "ride_fix.h"
#include "ride_media.h"
#include "sd_ride.h"
#include "fusion_log.h"
#include "flight_forecast.h"
#include "endurance.h"
#include "../../../tools/ridebook/rail_radio.hpp"
#include "gps_replay.h"
#include "gnss_probe.h"
#include "receiver_link.h"
#ifdef H752_GNSS_LAB
#include <Preferences.h>
#include "sky_survey.h"
#include "flash_skyline.h"
#include "card_skyline.h"
#endif
#include "refresh_budget.h"
#include "trip_screens.h"
#include "trip_store.h"
#include "junction_picker.h"
#include "boarding_screen.h"
#include "through_ride.h"
#include "trip_strip.h"
#include "boot_tap.h"
#include "usb_command.h"
#include "usb_drive.h"
#include "badge_clock.h"
#include "panel_ui.h"
#include "swiss_map.h"
#include "map_scroll.h"
#include "endurance_map.h"
#include "rail_ribbon.h"
#include "position_evidence.h"
#include "field_trips.h"
#include "station_lead.h"
#include "rail_height.h"
#include "line_motion.h"
#include "rail_display.h"
#include "power_trace.h"
#include "battery_reserve.h"
#include "pcf_clock.h"
#include "phone_screen.h"
#include "phone_radio.h"
#include "phone_fusion.h"
#include "assist_window.h"
#include "phone_cache.h"
#include "radio_pins.h"
#include "trial_store.h"
#ifndef H752_EUROPE
#include "trial_radios.h"
#include "trial_map.h"
#include "trial_schedule.h"
#endif
#ifdef H752_ATLAS_PROFILE
#include "sd_sleep_probe.h"
#include "usb_battery.h"
#endif
#include "card_terrain.h"
#if defined(H752_PACK_TRIAL) || defined(H752_MOTION_BUILD)
#include "motion_trial.h"
#endif
#include "card_power.h"
#include "card_calls.h"
#include "journey_tape.h"
#include "journey_choice.h"
#include "journey_stations.h"
#include "journey_playback.h"
#include "card_network.h"
#ifdef H752_PAGE_CODECS
#include "page_codecs.h"
#endif
#ifdef H752_CODEC_PROBE
#include "codec_probe.h"
#endif

extern "C" bool btInUse(){return true;} // controller shared by the intermittent phone link and radio test

SET_LOOP_TASK_STACK_SIZE(32768);
namespace {
#ifdef H752_EUROPE
constexpr bool sdOnly=true;
extern const uint8_t quickStart[] asm("_binary_quick_bin_start"),quickEnd[] asm("_binary_quick_bin_end");
extern const uint8_t traceStart[] asm("_binary_replay_bin_start"),traceEnd[] asm("_binary_replay_bin_end");
#else
constexpr bool sdOnly=false;
#endif
badge::Book book;field::Tracker<badge::Book> tracker(book);badge::Nmea nmea;badge::EpochTicks fixTicks;badge::FixBatch batch;
badge::GnssSky sky;badge::ReceiverProbe rxProbe;badge::SkyLog* skyLog=nullptr;uint32_t lastPoll=0;int lastRxQuality=-1;
badge::ReceiverLink rxLink;badge::ReceiverWindow rxWindow;
badge::ReceiverAid receiverAid;
#if defined(H752_ATLAS_PROFILE) && defined(H752_ACQUIRE_BENCH)
// USB comparison only. Keep the receiver's backup state in both arms.
static bool skipStartupAid=false;
static constexpr uint32_t AcquisitionNapSeconds=15;
#endif
float lastRadius=0;
badge::ReceiverWindow::Counts rxCounts(){
    return {nmea.gga,nmea.rmc,nmea.bad,sky.lists,sky.completeLists,nmea.ggaUtcMs};
}
void rxReport(int rate){
    auto& w=rxWindow;
    Serial.printf("RXWIN baud=%d epochs=%u clean=%u gap_ms=%u burst_ms=%u rmc_ms=%u irregular=%u pairs_lost=%u sky_lost=%u errors=%u windows=%u room_ms=%u naps=%u slept_ms=%u late=%u over_ms=%u blocked=%d retimed=%u stop=%u\n",
        rate,w.epochs,w.clean,w.gap,w.burst,w.lag,w.missed,w.incomplete,w.skyLost,w.errors,w.opportunities,w.availableMs,
        w.naps,w.slept,w.late,w.maxOver,w.blocked,w.retimed,w.stopReason);
}
#ifdef H752_GNSS_LAB
badge::ReceiverLab rangeLab;uint32_t labRmc=UINT32_MAX,labRmcAt=0;
void labSend(const uint8_t* d,size_t n){Serial1.write(d,n);}
void interruptReceiverLab(uint32_t now){bool restore=rangeLab.restoring();rangeLab.interrupt(now,labSend);if(restore)Serial1.flush();labRmc=UINT32_MAX;}
#endif
bool receiverBusy(){
#ifdef H752_GNSS_LAB
    return rangeLab.active() || rangeLab.restoring();
#else
    return rxProbe.survey.busy();
#endif
}
badge::SwissGraph swiss;field::Tracker<badge::SwissGraph,true> netTracker(swiss);
extern const uint8_t swissStart[] asm("_binary_swiss_bin_start"),swissEnd[] asm("_binary_swiss_bin_end");
extern const uint8_t scenicStart[] asm("_binary_scenic_bin_start"),scenicEnd[] asm("_binary_scenic_bin_end");
badge::GpsReplay replay;badge::Terrain relief;badge::LakeShapes lakes;badge::CloseRelief closeShade;
badge::card::TerrainCard sdTerrain;field::V receiverCentre{};bool sawCentre=false;
extern const uint8_t closeStart[] asm("_binary_close_bin_start"),closeEnd[] asm("_binary_close_bin_end");
extern const uint8_t terrainStart[] asm("_binary_terrain_bin_start"),terrainEnd[] asm("_binary_terrain_bin_end");
extern const uint8_t lakeStart[] asm("_binary_lakes_bin_start"),lakeEnd[] asm("_binary_lakes_bin_end");
badge::Page displayed=badge::countryPage(),manualPage{};badge::MapGesture chartGesture;badge::ScrollSheet scrollSheet;
bool netTrack=false,vectorBase=false,detached=false,manualDirty=false,touchMap=false;
int netVotes=0,vectorTarget=10000;uint32_t vectorAt=0;badge::View manualView=badge::View::Rail;
badge::Location live;EPD_Painter1bit screen(EPD1B_PRESET);
uint8_t *base,*frame;alignas(field::Marker) uint8_t markerMem[sizeof(field::Marker)];field::Marker* marker=nullptr;
using badge::View;badge::Navigation nav;View& view=nav.view;
badge::RailHeight railHeight;char paintedHeight[8]={};
extern const uint8_t heightsStart[] asm("_binary_heights_bin_start"),heightsEnd[] asm("_binary_heights_bin_end");
extern const uint8_t portalStart[] asm("_binary_portals_bin_start"),portalEnd[] asm("_binary_portals_bin_end");
ridebook::RailPortals portals;ridebook::RailRadio radioTrack;uint32_t throughAt=0;
badge::FieldTrips regions;ridebook::StationPlaces places;badge::RideEpochs rideEpochs;
int pendingLine=-3,lineVotes=0;uint32_t voteAt=0;
extern const uint8_t tracksStart[] asm("_binary_tracks_bin_start"),tracksEnd[] asm("_binary_tracks_bin_end");
extern const uint8_t speedsStart[] asm("_binary_speeds_bin_start"),speedsEnd[] asm("_binary_speeds_bin_end");
extern const uint8_t travelStart[] asm("_binary_travel_bin_start"),travelEnd[] asm("_binary_travel_bin_end");
const char* otherStation(uint32_t id){return regions.station(id);}
ridebook::Timetable timetable;ridebook::RideSession trip;badge::JunctionPicker picker;badge::JunctionLog sightings;badge::NamedTrain visiblePicks[5];uint32_t pickerEdition=0,visibleEdition=0;badge::Face faces[3];
ridebook::PickerEnds ends;bool triedEnds=false;uint32_t junctionAt=0,junctionUtc=0;badge::NamedTrain contender;int junctionCount=-1;
bool splash=true,cardVisible=false,manualClear=false,refreshDue=false,retryPage=false;uint32_t cardAt=0,tripDrawAt=0;float fixCorrection=-1;badge::SpeedReading measuredSpeed;
badge::RefreshBudget refresh;h752::BatteryClock batteryClock;h752::BatteryTime batteryTime;
bool ready=false,hasFix=false,lowPower=false,tripped=false,redraw=true;
badge::BatteryReserve reserve;
void recordRide(const badge::RideReading& r);
badge::eco::Policy ecoPolicy;uint32_t ecoPaintAt=0;bool ecoActive=false;void enduranceStop(const char* reason="view");void enduranceReport();
h752::Sample battery;uint32_t baudAt,lastPower,lastTick,lastFix;
// Sample map work on the loop core. Keep serial I/O out of the paint path.
// Microsecond subtraction also works over a timer wrap.
struct MapCadence {
    uint32_t samples=0,late=0,longGap=0,worst=0,between=0,model=0,sheet=0,ribbon=0,submit=0,stale=0;
    uint32_t start=0,end=0,publishes=0,markerMoves=0,interval[48]{};
    void restart(){start=0;}
    void begin(){
        uint32_t now=micros();
        if(start){
            uint32_t dt=now-start;late+=dt>=60000;longGap+=dt>=100000;
            worst=std::max(worst,dt);between=std::max(between,now-end);
            ++interval[std::min(dt/5000,47u)];
        }
        ++samples;start=now;
    }
    void span(uint32_t& peak,uint32_t from){peak=std::max(peak,uint32_t(micros()-from));}
    void report(){
#ifdef H752_ATLAS_PROFILE
        auto& b=badge::ribbonTiming;
        Serial.printf("PERF ribbon frames=%u worst=%u setup=%u paint=%u project=%u restore=%u paths=%u strokes=%u\n",
            b.frames,b.worst,b.setup,b.paint,b.project,b.restore,b.paths,b.strokes);
        b={};
#endif
        auto percentile=[&](unsigned q){
            unsigned n=0;for(unsigned i:interval)n+=i;
            if(!n)return 0u;
            unsigned sum=0;
            for(unsigned i=0;i<47;++i){sum+=interval[i];if(sum*100>=q*n)return (i+1)*5;}
            return (worst+999)/1000;
        };
        Serial.printf("MAPTIME core=%u ticks=%u ge60ms=%u ge100ms=%u max_us=%u between_us=%u model_us=%u base_us=%u ribbon_us=%u submit_us=%u resampled=%u submitted=%u moves=%u p50_bound_ms=%u p95_bound_ms=%u\n",
            unsigned(xPortGetCoreID()),samples,late,longGap,worst,between,model,sheet,ribbon,submit,stale,publishes,markerMoves,percentile(50),percentile(95));
        *this={};
    }
} cadence;
badge::BootTap boot;badge::PanelTouch touch;badge::PanelUI ui(screen,touch);badge::LightLevel light;
badge::Part annual;
extern const uint8_t zoneStart[] asm("_binary_zones_flash_bin_start"),zoneEnd[] asm("_binary_zones_flash_bin_end");
badge::GpsClock gpsClock;badge::WorldZones zones;badge::ZoneLatch zone;bool clockReported=false;
#ifdef H752_CODEC_PROBE
badge::CodecProbe codec;
#endif
View pickerParent=View::Trip;char clockLine[6]={},paintedClock[6]={};uint32_t clockAt=0;
ridebook::TunnelAnchor anchor{};ridebook::RailFusion railFusion;badge::TripStrip strip;char tripLine[66]={},paintedTrip[66]={};bool twoRows=false;uint32_t stripAt=0,stripVersion=0;
bool rail=false;int baud=9600,current=-1,reverseCount=0;char prevStatus[68]={};
bool resumeCamera=false;badge::LineMotion motion;badge::RailDisplay seat;
float lineLength(int line){return line>=0?regions.length(line):book.routeLength();}
badge::StationLead stationLead;
field::Pose linePose(int line,float s,int d,float v,field::State state){return line>=0?stationLead.pose(regions,line,s,d,v,state):book.routePose(s,d,v,state);}
ridebook::RunKey inkTrain{};uint64_t inkTable=0;int inkCall=-1;badge::FusionLog fusionLog;
void printInnovation(const badge::FusionLog::Row& r){auto& z=r.residual;
    Serial.printf("INNOV ms=%lu line=%d run=%d platform=%d age_ms=%lu obs_mps=%.1f pred_mps=%.1f plan_mps=%.1f ds_m=%.0f s_z=%.1f dv_mps=%.1f v_z=%.1f pace_z=%.1f\n",
        (unsigned long)r.ms,r.line,r.run,r.platform,(unsigned long)r.age,r.observed,r.predicted,r.planned,z.along,z.positionZ,z.speedDelta,z.speedZ,z.paceZ);
}
using Trace=badge::PowerTrace<720>;Trace* trace=nullptr;badge::Work work;badge::Bench bench;uint32_t traceAt=0;
uint32_t sleepCount=0,bootId=0;volatile bool wakePressed=false;
badge::OffPage offAlert=badge::OffPage::Battery,offDrawn=badge::OffPage::Unknown;
void IRAM_ATTR catchWake(){wakePressed=true;}
void powerReport(){Serial.printf("POWER boot=%08lx reset=%d resumes=%lu uptime_ms=%lu\n",
    (unsigned long)bootId,int(esp_reset_reason()),(unsigned long)sleepCount,(unsigned long)millis());}
// Count erased sectors with read-only partition access. The filesystem stays unmounted.
void storageReport(){
    const auto* app=esp_ota_get_running_partition();const auto* fs=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_SPIFFS,nullptr);
    uint32_t erased=0;bool complete=fs && !(fs->size%4096);alignas(4) uint8_t bytes[1024];
    for(size_t off=0;complete && off<fs->size;off+=4096){bool blank=true;
        for(unsigned j=0;j<4096 && blank;j+=sizeof(bytes)){
            if(esp_partition_read(fs,off+j,bytes,sizeof(bytes))!=ESP_OK){complete=blank=false;break;}
            blank=std::all_of(bytes,bytes+sizeof(bytes),[](uint8_t b){return b==255;});}
        if(blank)erased+=4096;
    }
    Serial.printf("STORE flash=%u psram=%u app=%s slot=%u fs=%u fs_erased=%ld\n",ESP.getFlashChipSize(),unsigned(esp_spiram_get_size()),
        app?app->label:"?",app?app->size:0,fs?fs->size:0,complete?long(erased):-1L);
}
badge::OffPage offState(){
    switch(h752::supply(battery)){
        case h752::Supply::Usb:return badge::OffPage::Usb;
        case h752::Supply::Battery:return offAlert;
        default:return badge::OffPage::Unknown;
    }
}

unsigned actualLight();int trialTraceTag();
bool gpsPower(bool on){
#ifdef H752_GNSS_LAB
    if(!on && rail)interruptReceiverLab(millis());
#endif
    bool ok=h752::updateReg(h752::Expander,2,1,on?1:0) && h752::updateReg(h752::Expander,6,1,0);
    bool previous=rail;
    int input=h752::readReg(h752::Expander,0);rail=ok && input>=0 && (input&1);
#if defined(H752_ATLAS_PROFILE) && defined(H752_ACQUIRE_BENCH)
    if(rail!=previous)skipStartupAid=false;
#endif
    if(rail!=previous){radioTrack.interrupt();sky={};rxProbe.reset();nmea.height={};lastRxQuality=-1;
        rxLink={};rxWindow.reset(rxCounts());baudAt=millis();receiverAid={};receiverAid.powered=baudAt;}
    Serial.printf("GNSS supply requested=%d observed=%d read_ok=%d\n",on,rail,ok && input>=0);
    return ok && input>=0 && rail==on;
}
// Measure identification from the first dated corridor fix, separately from boot / GNSS acquisition.
struct RideProbe {
    uint32_t first=0,matched=0,reported=0;int candidates=-1;ridebook::RunKey run{},guess{};bool confirmed=false;
    void note(uint32_t now){
        if(!first && trip.position.utc)first=now;
        if(!matched && first && trip.service.run>=0)matched=now;
        if(candidates==int(trip.service.candidates) && run.run==trip.service.run && run.date==trip.service.date &&
           confirmed==trip.service.confirmed && ridebook::sameRun(guess,trip.service.guess) && now-reported<30000)return;
        report(now);
    }
    void report(uint32_t now){
        reported=now;candidates=trip.service.candidates;run=trip.service;guess=trip.service.guess;confirmed=trip.service.confirmed;
        Serial.printf("RIDE auto uptime_ms=%lu first_route_ms=%ld first_match_ms=%ld candidates=%d train=%s confirmed=%d observations=%u route_now=%d guess=%s\n",
            (unsigned long)now,first?long(first):-1L,matched?long(matched-first):-1L,candidates,run.run<0?"--":timetable.label(run.run),
            confirmed,unsigned(trip.events.n),bool(trip.freshPosition(now).utc),guess.run<0?"--":timetable.label(guess.run));
        auto used=trip.displayTrain();Serial.printf("RIDE display=%s source=%s anchor_utc=%lu\n",used.run<0?"--":timetable.label(used.run),trip.selected.run>=0?"rider":trip.reference().run>=0?"automatic":"guess",(unsigned long)anchor.fix.utc);
        ridebook::Visit open;bool stopped=trip.meter.current_stop(open);
        Serial.printf("DWELL speed_epochs=%lu position_only=%lu near_epochs=%lu place=%lu distance_m=%d ambiguous=%d open_s=%ld closed=%u\n",
            (unsigned long)trip.speedFixes,(unsigned long)trip.positionFixes,(unsigned long)trip.nearFixes,
            (unsigned long)trip.place.id,trip.place.metres,trip.place.ambiguous,stopped?long(open.observed_ms()/1000):-1L,
            trip.meter.visit_count+trip.meter.excess_visits);
    }
} probe;
void printSky(const char* tag,const badge::SkyLog::Row& r){
    const auto& s=r.sky;
    Serial.printf("%s ms=%lu listed=%d cn=%d ge25=%d best=%d fourth=%d gp=%u gl=%u ga=%u bd=%u qz=%u gi=%u gn=%u groups=%02x q=%d used=%d dim=%d rmc=%c mode=%c usb=%d light=%d view=%d frames=%lu\n",
        tag,(unsigned long)r.ms,s.listed,s.signal,s.over25,s.best,s.fourth,s.bySystem[0],s.bySystem[1],s.bySystem[2],s.bySystem[3],
        s.bySystem[4],s.bySystem[5],s.bySystem[6],s.systems,s.quality,s.used,s.dimension,s.rmc,s.mode,r.usb,r.light,r.view,(unsigned long)r.frames);
}
void receiverReport(){
    Serial.printf("RX family=%s cfg_replies=%u ver_replies=%u rf_replies=%u mask=%d model=%d fixmode=%d min_sv=%d min_cn=%d min_elev=%d noise=%d agc=%d jam=%d cw=%d ant_power=%d rf_ant=%s last_txt_ant=%s txt_casic=%d txt_ublox=%d\n",
        rxProbe.name(),rxProbe.cfgReplies,rxProbe.verReplies,rxProbe.rfReplies,rxProbe.mask,rxProbe.model,rxProbe.fixMode,
        rxProbe.minSv,rxProbe.minCn,rxProbe.minElev,rxProbe.noise,rxProbe.agc,rxProbe.interference,rxProbe.cw,rxProbe.antPower,
        badge::GnssSky::antName(rxProbe.antenna),badge::GnssSky::antName(sky.antenna),sky.casicText,sky.ubloxText);
}
void exportSky(){
    Serial.printf("RFLOG begin boot=%08lx count=%u\n",(unsigned long)bootId,skyLog?skyLog->count:0);
    unsigned n=0;if(skyLog)skyLog->each([&](const badge::SkyLog::Row& r){printSky("RFLOG",r);if(!(++n%16))delay(1);});
    Serial.println("RFLOG end");
}
#include "card_device.inc"
// Sample on the awake badge, also on battery with the USB cable out. No serial input is required.
bool radioObservation(uint32_t now,const badge::SkyReading& skyNow){
    ridebook::RadioNoise tuning;
    auto observe=[&](ridebook::RailRadio& radio,int line,float open=0.f){
        return radio.sample(now,line,skyNow.systems,skyNow.listed,skyNow.signal,skyNow.over25,skyNow.quality,
                            skyNow.bySystem[1],tuning,open);
    };
    if(europeanTimes()){
        if(cardRide->connection.active || !observe(cardRide->radio,0,automaticRailMass()*cardRide->passage.openTrack(now,tuning)))return false;
        cardRide->condition(now);
        return true;
    }
    int line=regions.active();if(!portals.count(line) || !observe(radioTrack,line))return false;
    ridebook::RailFusion::condition(timetable,trip,anchor,now,radioTrack,portals);
    auto key=trip.displayTrain();auto p=trip.joint.find(key);
    if(p){
        const auto& r=radioTrack.latest();
        Serial.printf("BELIEF RF train=%s reports=%u ratio=%.3f weight=%.3f log_gain=%.3f other=%.3f\n",
            timetable.label(key.run),p->reports,r.likelihood(1,0)/r.likelihood(0,1),r.weight,p->logGain(),p->probability(true));
    }
    return true;
}
using badge::MapEstimate;
badge::PositionEvidence evidence;
MapEstimate positionAt(uint32_t now){
    MapEstimate e;
    if(lowPower)return e;
    if(sdOnly){
        if(timedPath() || (cardRide && cardRide->connection.located) ||
           ((hasFix || (cardRide && cardRide->providers.available())) && europeanTrack()))cardPosition(e,evidence.density,now);
        return e;
    }
    const int line=regions.active();
    bool fromCall=trip.fromCall() && trip.hint.line==line;
    bool bound=trip.selected.run>=0 || (trip.bound() && !seat.atStation());
    if(!hasFix && !fromCall && !bound)return e;
    auto project=[&](float s,int d,float v,field::State k){return linePose(line,s,d,v,k);};
    bool fresh=hasFix && anchor.fix.utc && now-anchor.at<=3000;
    bool gap=!hasFix || now-lastFix>3000;
    // A previous automatic match can outlive the last rail of the flash map.
    // Once the card covers the fix, use its local graph in place of that old prediction.
    bool onCard=europeanTrack();
    auto& d=evidence.density;
    if(timedPath() && !fromCall){
        cardPosition(e,d,now);
        return e;
    }
    if((!onCard || trip.selected.run>=0 || fromCall) &&
       (bound || fromCall || (!seat.atStation() && !seat.independent() && (line>=0 || !netTrack)))){
        auto q=railFusion.query(timetable,trip,anchor,now);
        bool supported=hasFix && anchor.fix.utc && int32_t(lastFix-anchor.at)<=3000 &&
                       live.s>=0 && live.lateral2<=400*400;
        if(e.service(q.estimate,q.density,bound,fresh,supported,project)){
            e.axes.cover[0]=&portals;e.axes.line=line;
            return e;
        }
    }
    if(!hasFix || fromCall)return e;
    // The unused service posterior stays in RailFusion. Use the existing
    // profile storage for rail hypotheses without a dated service.
    if(onCard){
        cardPosition(e,d,now);
        return e;
    }
    if(awayFromGraph && !replay.active() && !badge::ChartBounds{}.contains(receiverCentre))return e;
    if(seat.atStation()){seat.stationEstimate(e,d,now);return e;}
    // A gap changes the process uncertainty, not the set of possible tracks.
    // Apply the directional speed strip to the same observation when available.
    badge::Coast coast;field::TravelLimit limit;
    if(line>=0 && !seat.independent()){
        coast=motion.predict(line,now,lineLength(line),regions.limits(line));
        float distance=fabsf(coast.chain-motion.chain);
        if(coast.ok && (distance+.1f<motion.mps*std::min((now-motion.at)*.001f,field::UnassistedSeconds)))
            limit={motion.at*.001f,distance,coast.speed};
    }
    if(netTrack)e.network(d,netTracker,now*.001f,gap?"track-coast":netTracker.wideMatch()?"wide-rail":"receiver",limit);
    else e.network(d,tracker,now*.001f,gap?"track-coast":"receiver");
    if(e.visible()){
        if(!netTrack)e.loc=book.projectedLocation(e.pose,live);
        else if(line>=0 && !seat.independent())e.loc=regions.on(line,e.pose.p,e.pose.d,e.pose.v,0,150).loc;
    }else if(!seat.independent() && !e.line(d,motion,coast,now,lineLength(line),project)){
        auto& m=seat.measured();
        e.line(d,m,m.predict(line+1,now,lineLength(line)),now,lineLength(line),project);
    }
    e.stationUnresolved=trip.place.id && e.pose.v<1;
    return e;
}
badge::LabelFrames labelFrames;
bool densityEnabled=false;
uint32_t densityAt=0;
void inspectPosition(const MapEstimate& s,uint32_t now){
    if(s.queried && s.axes.trace && timedPath()){
        auto& b=cardRide->passage.active();
        evidence.read(b.tt,b.trip,b.fusion,b.anchor,now,s.train,s.source,s.loc.s,true,s.scheduleOnly,s.density(),&s.axes);
        return;
    }
    evidence.read(timetable,trip,railFusion,anchor,now,s.train,s.source,s.loc.s,s.queried,s.scheduleOnly,s.density(),&s.axes);
    if(s.scheduleOnly && trip.hint.observed){
        using badge::boarding::Relation;
        auto& b=trip.hint;auto q=timetable.plan(b.key);
        if(b.call<q.n)std::snprintf(evidence.hint,sizeof(evidence.hint),"%s: %.28s   /   lag %+d s",
            b.relation==Relation::Here?"Here":b.relation==Relation::Previous?"Previous":"Next",timetable.name(q.stop(b.call).id),b.lag);
    }
}
void toggleDensity(){
    densityEnabled=!densityEnabled;
    bool saved=badge::savePreference("band",densityEnabled);
    Serial.printf("BELIEF band=%u saved=%u\n",unsigned(densityEnabled),unsigned(saved));
}
#include "flight_device.inc"
#include "journey_device.inc"
#ifdef H752_GNSS_LAB
#include "receiver_lab_device.inc"
#endif
void gnssReport(uint32_t now){
    if(saved::tape){saved::status();now=rideNow(now);}
    RadioOrigin prior;
    if(hasFix){auto p=netTrack?netTracker.predict(now*.001f):tracker.predict(now*.001f);
        Serial.printf("MATCH state=%d nearest_m=%.1f correction_m=%.1f graph=%s\n",int(p.state),netTrack?netTracker.nearestMetres:tracker.nearestMetres,fixCorrection,netTrack?"CH":"pilot");}
    if((hasFix || trip.fromCall() || timedPath() || (sdOnly && cardRide && cardRide->connection.located)) && !lowPower){
        auto e=positionAt(now);auto& f=e.train.point;
        flightForecast(now,&e);
        if(e.visible() && f.ok)prior={f.chain,f.dir,e.axes.cover[0],e.axes.line};
        Serial.printf("FUSION source=%s line=%d fix_age_ms=%lu marker_mps=%.1f plan_mps=%.1f sx_m=%.0f sv_mps=%.1f measured_lag_s=%.0f eta_delay_s=%d speed_known=%d anchor_call=%d anchor_wait=%.4f p25=%.3f hollow=%d reports=%u sky=%u tracks=%u ptrack=%.3f\n",
            e.source,regions.active(),(unsigned long)(hasFix?now-lastFix:UINT32_MAX),e.pose.v,f.ok?f.scheduleMps:NAN,
            e.visible()?e.train.positionSpread:NAN,f.ok?e.train.speedSpread:NAN,e.train.measuredLag,f.delay,measuredSpeed.kmh(now)>=0 || e.speedKnown,
            e.train.departure.call,e.train.departure.waiting,e.train.nearby,e.hollow(),e.train.reports,e.train.views,e.train.trackCount,e.train.trackProbability);
    }else flightForecast(now,nullptr);
    Serial.printf("GNSS baud=%d rail=%d bytes=%lu valid=%lu bad=%lu rmc=%lu gga=%lu fix=%lu used=%d view=%d q=%d age_ms=%ld\n",
        baud,rail,(unsigned long)nmea.bytes,(unsigned long)nmea.good,(unsigned long)nmea.bad,(unsigned long)nmea.rmc,
        (unsigned long)nmea.gga,(unsigned long)nmea.fixes,nmea.used,nmea.view,nmea.quality,hasFix?long(now-lastFix):-1L);
    if(!ready || replay.active() || lowPower || !rail)return;
    rxReport(baud);
    auto src=h752::supply(battery);
    badge::SkyLog::Row row{now,uint32_t(screen.framesCompleted()),sky.sample(now),
        int8_t(src==h752::Supply::Usb?1:src==h752::Supply::Battery?0:-1),int8_t(actualLight()),int8_t(view)};
    bool accepted=radioObservation(now,row.sky);
    flightRF(now,row.sky.quality,accepted?&prior:nullptr);printSky("RF",row);if(skyLog)skyLog->add(row);
}
// Only the diagnostic trace and bench classifier use the measured source.
// The reserve and power-off guards always use the physical charger state.
#ifdef H752_ATLAS_PROFILE
namespace usbTest {badge::UsbBattery window;}
#endif
h752::Supply measuredSupply(const h752::Sample& s){
#ifdef H752_ATLAS_PROFILE
    auto& test=usbTest::window;
    if(test.mode)return test.measuring(s,tripped)?h752::Supply::Battery:h752::Supply::Unknown;
#endif
    return h752::supply(s);
}
void capturePower(const h752::Sample& s,int remaining,int event=0){
    uint32_t now=millis();if(!trace || (!event && now-traceAt<4900))return;traceAt=now;
    auto src=measuredSupply(s);int source=src==h752::Supply::Usb?1:src==h752::Supply::Battery?0:-1;
    trace->add({now,uint32_t(screen.framesCompleted()),work,int16_t(s.mv),int16_t(s.ma<0?INT16_MIN:s.ma),
        int16_t(s.avg<0?INT16_MIN:s.avg),int16_t(remaining),int8_t(source),int8_t(rail),int8_t(hasFix && now-lastFix<=3500),
        int8_t(actualLight()),int8_t(ui.panelGood.load()),int8_t(view),int8_t(event),int8_t(trialTraceTag())});
}
void exportPower(){
    unsigned n=0;Serial.printf("PWR1 begin boot=%08lx count=%u\n",(unsigned long)bootId,trace?trace->count:0);
    if(!trace){Serial.println("PWR1 end");return;}
    trace->each([&](const badge::PowerPoint& p){
        Serial.printf("PWR1 %lu,%lu,%lu,%lu,%lu,%lu,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
            (unsigned long)p.ms,(unsigned long)p.frames,(unsigned long)p.work.paints,(unsigned long)p.work.clears,
            (unsigned long)p.work.bases,(unsigned long)p.work.drawMs,p.mv,p.ma,p.avg,p.remaining,
            p.supply,p.gps,p.fix,p.light,p.panel,p.view,p.event,p.bench);if(!(++n%24))delay(1);
    });Serial.println("PWR1 end");
}
void stopBench();
void selectView(View);
#include "usb_data_device.inc"
void sleepNow(bool timerTest=false,bool testNap=false,bool resultRest=false,uint32_t seconds=3);
void present(uint32_t now,bool settle=false);
void changedView();
#if !defined(H752_EUROPE) || defined(H752_ATLAS_PROFILE)
bool trialSafe(const h752::Sample& s){
    return h752::supply(s)==h752::Supply::Battery && !tripped && !lowPower && !(s.fault&0x7f) &&
        !(s.battery&0x0c40) && s.soc>=30 && s.soc<=100 && s.temp>=2782 && s.temp<=3132 && s.mv>=3500;
}
#endif
#ifndef H752_EUROPE
#include "trial_device.inc"
int trialTraceTag(){return testOwns?32+int(trialRun.step):int(bench.phase);}
#else
// The full radio/power trial needs the fixture atlas in the internal-flash image.
constexpr bool testOwns=false;
unsigned actualLight(){return ecoActive?0:light.level;}
int trialTraceTag(){return int(bench.phase);}
#endif
#include "radio_power_device.inc"
#ifdef H752_ATLAS_PROFILE
badge::card::SleepProbe sdSleep;
#include "usb_battery_device.inc"
#include "sd_park_device.inc"
bool sdSleepSafe(const h752::Sample& s){
    return trialSafe(s) && !rail && !(h752::readReg(h752::Expander,0)&1) &&
           rideMedia.synced && !rideMedia.pending && !rideMedia.errors;
}
#endif
#include "next_camera_device.inc"
badge::CardPower cardPower;
namespace assist { static badge::phone::NightRun night; }
void measureCardPower(int remaining){
    if(!ready || testOwns || ecoActive || bench.phase!=badge::Bench::Idle || replay.active() ||
       !rideMedia.room() || h752::supply(battery)!=h752::Supply::Battery){cardPower.gap();return;}
    badge::CardCounters c{rideCard.starts,rideCard.activeMs,rideMedia.synced,rideMedia.errors,sdTerrain.starts,
        sdTerrain.activeMs,sdTerrain.readBytes,sdTerrain.hits(),uint32_t(screen.framesCompleted()),work.bases};
    badge::FlightRow r;
    if(cardPower.sample(millis(),remaining,int16_t(battery.ma),battery.mv,uint8_t(view),actualLight(),rail,c,r)){
        r.boot=bootId;r.run=ESP.getFreePsram()/1024;r.candidates=ESP.getMaxAllocPsram()/1024;
        flightAdd(r);
    }
}
void powerCheck(){
    battery=h752::sample();
    // HWCDC keeps a 100 ms timeout per write after the first connection.
    // The full transmit queue must never pace the receiver on battery.
    bool waitForUsb=h752::supply(battery)==h752::Supply::Usb && bool(Serial) && Serial.availableForWrite()>0;
#ifdef H752_ATLAS_PROFILE
    if(usbTest::ecoRun.mode)waitForUsb=usbTest::ecoRun.mode==1;
#endif
    Serial.setTxTimeoutMs(waitForUsb?100:0);
    const char* action=h752::policy(battery,tripped);h752::print(action,battery);
#ifdef H752_ATLAS_PROFILE
    usbTest::check(battery,millis());
#endif
    auto reading=h752::powerReading(battery);
    if(assist::night.active)assist::night.sample(millis(),int16_t(battery.ma));
    capturePower(battery,reading.clock.remaining);measureCardPower(reading.clock.remaining);batteryTime=batteryClock.update(reading,millis());
    Serial.printf("BAT time flow=%d min=%d approx=%d tte=%d ttf=%d\n",int(batteryTime.flow),batteryTime.minutes,
                  batteryTime.approximate,reading.clock.empty,reading.clock.full);
    if(bench.phase!=badge::Bench::Idle){
        auto old=bench.phase;auto source=measuredSupply(battery);
        bench.update(millis(),source==h752::Supply::Battery,source==h752::Supply::Usb,
                     ready && !lowPower && !tripped && battery.valid() && battery.soc>=30 && view==View::Menu);
        benchTransition(old);
    }
#ifndef H752_EUROPE
    trialReading(battery,millis());
#endif
}
#include "rtc_device.inc"
namespace assist {
badge::phone::Panel panel;
void restore();
void screenChange();
void launch(badge::phone::Kind,bool automatic=false,bool diagnostic=false);
void cacheProbe();
void tripReset(uint32_t);
void reportOrbits();
void reportNight();
void cancelNight();
void button(badge::Target);
}
void toggleReplay(uint32_t now);
void changedView(){
    if(view==View::History && saved::tape)nav.enter(View::Playback);
    if(view!=View::History)saved::browser.reset();
    if(view!=View::Menu && bench.phase!=badge::Bench::Idle)stopBench();
    aheadMap::forget();cadence.restart();
    if(view==View::Phone && replay.active())toggleReplay(millis());
    assist::screenChange();
    if(view!=View::Endurance){reserve.automatic=false;enduranceStop();}
    if(view==View::Endurance)detached=false;
    ui.load(true);
#ifndef H752_EUROPE
    if(replay.active() && view==View::BatteryTest)toggleReplay(millis());
    if(view!=View::BatteryTest)leaveTrial("Test paused. Resume when ready.");
#endif
    chartGesture.end();scrollSheet.forget();touchMap=false;splash=false;cardVisible=false;redraw=true;
    offAlert=badge::OffPage::Battery;offDrawn=badge::OffPage::Unknown;
}
void peripheralsOff(){
    flightCardTick(millis(),!testOwns && rail && !lowPower && !tripped && bench.phase==badge::Bench::Idle,true);
#ifdef H752_ATLAS_PROFILE
    if(usbTest::variant){
        auto step=usbTest::variant;
        int pins=h752::readReg(h752::Expander,0);
        bool safe=canParkCard() && rail && pins>=0 && (pins&1);
        usbTest::expectedRail=sdPark::park(step,safe);
    }else if(sdSleep.armed){gpsPower(false);releaseRadioPins();}
    else
#endif
    {if(gpsPower(false))parkRadioPins();else releaseRadioPins();}
    screen.setIdleTimeout(0);screen.powerOff();touch.sleep();
    analogWrite(11,0);ledcDetachPin(11);pinMode(11,OUTPUT);digitalWrite(11,LOW);
}
void peripheralsOn(){
    openRadioPort();gpsPower(!lowPower);
    touch.begin();analogWrite(11,light.duty());
    // The driver counts idle seconds separately from powerOff(). Pair the two manual rail transitions.
    screen.powerOn();screen.setIdleTimeout(5);ui.wake(frame);
}
void sleepNow(bool timerTest,bool testNap,bool resultRest,uint32_t seconds){
    if(!ready || esp_sleep_enable_ext0_wakeup(GPIO_NUM_0,0)!=ESP_OK)return;
    if(saved::tape){toggleReplay(millis());selectView(nav.lastMap);}
    assist::cancelNight();
    badge::phone::radio::stop();rtc::update(millis());ui.load(true);stopBench();
#ifndef H752_EUROPE
    leaveTrial("Test paused for sleep.");
    btst::Nap nap;bool full=testNap && trialHead.valid() && !trialHead.closed && trialNext==btst::Steps;
    if(testNap && !trialSafe(h752::sample())){esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT0);trialFault("Check battery power before sleep.");redraw=true;return;}
#endif
    rtc_gpio_pullup_en(GPIO_NUM_0);rtc_gpio_pulldown_dis(GPIO_NUM_0);
    // Keep octal PSRAM alive with the map, the ink ledger and the open ride.
    esp_sleep_pd_config(ESP_PD_DOMAIN_VDDSDIO,ESP_PD_OPTION_ON);
    wakePressed=false;attachInterrupt(digitalPinToInterrupt(0),catchWake,FALLING);
#ifndef H752_EUROPE
    if(testNap || resultRest){
        badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};
        if(testNap)badge::drawTrialSleep(ink);else{
            bool pending=trialHead.valid() && !trialHead.closed && trialNext>0;
            badge::drawTrial(ink,pending?trialRun.result:trialLast,trialSleep,0,false,"Asleep. BOOT to wake.",pending,pending?trialNext:0);
        }
        ui.park();screen.paint(frame);
    }else
#endif
    {
    if(splash || !badge::mapView(view) || redraw || current<0 || twoRows){
        badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};
        if(sdOnly){
            if(current>=0 && badge::mapView(view) && !splash && !redraw)memcpy(frame,base,field::Plane);
            else ink.clear();
            badge::clearTripStrip(frame);
        }else badge::drawSwiss(swiss,ink,displayed,false,false,&relief,&lakes,&closeShade);
    }
    char line[37];h752::footer(line,-1,battery.soc,batteryTime,true);
    book.flag(frame,"BOOT to wake");book.status(frame,line);book.clock(frame,"");ui.park();screen.paint(frame);
    }
    auto before=h752::sample();int rem=h752::readReg(h752::Gauge,0x10,2);
#ifndef H752_EUROPE
    if(testNap){
        nap.id=full?trialHead.id:esp_random()|1u;nap.boot=bootId;nap.before=nap.latest=rem;
        if(!trialSafe(before) || !trialStore.put("napstart",nap)){
            detachInterrupt(digitalPinToInterrupt(0));esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT0);
            rtc_gpio_deinit(GPIO_NUM_0);pinMode(0,INPUT_PULLUP);ui.wake(frame);trialFault("Sleep test could not start.");redraw=true;return;}
    }
#endif
#ifdef H752_ATLAS_PROFILE
    bool compareSd=sdSleep.armed && !timerTest && !testNap && !resultRest && !reserve.retrying &&
                   !replay.active() && !testOwns && rail && trialSafe(before);
#endif
    capturePower(before,rem,1);cardPower.gap();
    rideEpochs.finish(recordRide);
    if(cardRide)cardRide->gap();
    rideEpochs={};trip.pause(millis());int64_t start=esp_timer_get_time();peripheralsOff();
    Serial.printf("POWER light sleep boot=%08lx test=%d\n",(unsigned long)bootId,timerTest);
    auto pull=detachUsbData();
    // Even an indefinite BOOT sleep must check the gauge before RAM loses power.
    bool watchdog=!before.valid() || (before.timer&0x30);
    esp_err_t err=ESP_OK;esp_sleep_wakeup_cause_t cause=ESP_SLEEP_WAKEUP_UNDEFINED;
    // The interrupt covers the long display update. During the timer checks
    // use EXT0 and the button level: the GPIO/RTC handover can cause an edge.
    detachInterrupt(digitalPinToInterrupt(0));
    bool napOk=!reserve.wakeForPower(millis(),before,tripped);
#ifdef H752_ATLAS_PROFILE
    sdSleep.begin(millis(),compareSd && sdSleepSafe(before));
#endif
    while(napOk && !wakePressed && digitalRead(0)!=LOW){
        int64_t interval=timerTest?std::min(seconds,20u)*1000000LL:watchdog?20000000LL:60000000LL;
#ifndef H752_EUROPE
        if(testNap){int64_t left=int64_t(btst::SleepMs)*1000-(esp_timer_get_time()-start);if(left<=0)break;
            interval=std::min(left,interval);}
#endif
#ifdef H752_ATLAS_PROFILE
        if(sdSleep.active)interval=sdSleep.PeriodUs;
#endif
        err=esp_sleep_enable_timer_wakeup(interval);if(err!=ESP_OK){napOk=false;break;}
        err=esp_light_sleep_start();cause=esp_sleep_get_wakeup_cause();
        if(err!=ESP_OK || cause!=ESP_SLEEP_WAKEUP_TIMER || timerTest || rtc_gpio_get_level(GPIO_NUM_0)==0)break;
        // Service an enabled charger watchdog while the screens and the receiver stay off.
        auto check=h752::sample();h752::policy(check,tripped);
        watchdog=!check.valid() || (check.timer&0x30);
        if(reserve.wakeForPower(millis(),check,tripped)){napOk=false;break;}
#ifdef H752_ATLAS_PROFILE
        if(sdSleep.active)sdSleep.sample(millis(),sdSleepSafe(check),check.ma,check.avg,check.mv);
#endif
#ifndef H752_EUROPE
        if(testNap){
            if(!trialSafe(check)){napOk=false;break;}
            uint32_t elapsed=(esp_timer_get_time()-start)/1000;
            if(elapsed-nap.ms>=600000){
                nap.ms=elapsed;nap.latest=h752::readReg(h752::Gauge,0x10,2);
                if(!trialStore.put("napstart",nap)){napOk=false;break;}
            }
        }
#endif
        rtc_gpio_deinit(GPIO_NUM_0);pinMode(0,INPUT_PULLUP);
    }
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_EXT0);
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
    rtc_gpio_deinit(GPIO_NUM_0);pinMode(0,INPUT_PULLUP);
#ifdef H752_ATLAS_PROFILE
    sdSleep.stop("interrupted");
#endif
    restoreUsbData(pull);
    int napCurrent=h752::readReg(h752::Gauge,12,2),napPins=h752::readReg(h752::Expander,0,2);
#ifdef H752_ATLAS_PROFILE
    usbTest::wake(err==ESP_OK && cause==ESP_SLEEP_WAKEUP_TIMER,napPins);
    if(usbTest::variant)sdPark::report(usbTest::variant);
#endif
    peripheralsOn();rtc::wake();
    uint32_t now=millis();uint64_t gap=(esp_timer_get_time()-start)/1000;trip.wake(now,gap);
    boot.begin(digitalRead(0)==LOW,now);batch={};nmea={};fixTicks={};
    // Drop partial UART epochs, keep the GPS epoch of the last real measurement.
    // The light-sleep clock advances while the rail filter, its path and the timetable anchor stay in RAM.
    resumeCamera=hasFix && current>=0;
    auto after=h752::sample();rem=h752::readReg(h752::Gauge,0x10,2);
    capturePower(after,rem,2);lastPower=now-5000;
    if(!testNap && !resultRest && !replay.active() && rideMedia.room()){
        auto r=flightBase(now,13);r.age=std::min<uint64_t>(gap,UINT32_MAX);r.x=napCurrent<0?INT32_MIN:int16_t(napCurrent);r.y=napPins;
        r.speed=rem;r.flags=uint8_t(cause);flightAdd(r);
    }
    baudAt=now;
#ifndef H752_EUROPE
    if(testNap){
        btst::SleepResult s{btst::SleepTag,nap.id,uint32_t(gap),nap.before,rem};
        if(napOk && err==ESP_OK && cause==ESP_SLEEP_WAKEUP_TIMER && trialSafe(after) && s.valid() && trialStore.put("sleep",s)){
            trialSleep=s;trialNote="Results saved. Sleeping again in one minute.";restLater=true;restAt=now;
            if(full){auto h=trialHead;h.closed=1;if(trialStore.put("head",h))trialHead=h;}
        }else{trialNote="Sleep interrupted or gauge unavailable. Try again.";
            if(!wakePressed && cause==ESP_SLEEP_WAKEUP_TIMER){restLater=true;restAt=now;}}
    }
    if(resultRest)trialNote="Check saved test results.";
#endif
    nav.enter(testNap || resultRest?View::BatteryTest:nav.lastMap);changedView();++sleepCount;
    Serial.printf("POWER resumed cause=%d err=%d gap_ms=%llu\n",int(cause),int(err),(unsigned long long)gap);powerReport();
}
void selectView(View next){nav.enter(next);changedView();}
eur::CallSheet calls;
void openCalls(uint32_t now,int move=0){
    if(!europeanTimes())return;
    ui.load(true);
    sdTerrain.beginFrame();bool ok=calls.load(*cardRide,sdTerrain.rideFiles(),rideNow(now),move);sdTerrain.finish(relief);
    Serial.printf("CALLS ok=%u start=%u count=%u\n",ok,calls.offset(),calls.count());
    selectView(View::Calls);
}
struct DemoHistory {
    uint16_t lengths[ridebook::SavedSlots]{};uint8_t rows[ridebook::SavedSlots][ridebook::MaxRecord];
    int read(unsigned slot,uint8_t* b,size_t cap){if(slot>=ridebook::SavedSlots || cap<lengths[slot])return -1;memcpy(b,rows[slot],lengths[slot]);return lengths[slot];}
    bool write(unsigned slot,const uint8_t* b,size_t n){if(slot>=ridebook::SavedSlots || n>ridebook::MaxRecord)return false;memcpy(rows[slot],b,n);lengths[slot]=n;return true;}
};
struct LiveBookmark {
    decltype(trip) ride=trip;decltype(tracker) filter=tracker;decltype(netTracker) net=netTracker;
    decltype(anchor) tunnel=anchor;decltype(motion) lineMotion=motion;decltype(live) location=live;decltype(measuredSpeed) speed=measuredSpeed;
    badge::JunctionLog historyFixes=sightings;badge::RailDisplay railSeat=seat;
    decltype(gpsClock) clock=gpsClock;decltype(zone) tz=zone;bool fixed=hasFix,network=netTrack;
    field::V centre=receiverCentre;bool hadCentre=sawCentre;
    uint32_t last=lastFix,at;int line=regions.active();DemoHistory history{};
    decltype(cardRide) savedRide;
    decltype(cardNet) savedNet;
    bool graph=awayFromGraph,table=awayFromTable;
    explicit LiveBookmark(uint32_t t):at(t){}
}* bookmark=nullptr;
template<class Use> bool withRideIdentity(Use use){
    auto s=trip.reference();
    bool usual=timetable.plan(s).typical;char name[32];std::snprintf(name,sizeof(name),"Usual %.25s",timetable.label(s.run));
    ridebook::Identity id{0,trip.startUtc,usual?0:s.date,usual?UINT32_MAX:uint32_t(s.run),timetable.tag,usual?name:timetable.label(s.run)};
    if(europeanTimes()){
        bool identified=cardRide->manual || cardRide->page.total==1;
        const char* label=identified?cardRide->choice.label:"";
        if(cardRide->stops.transferred && !identified)label="Trip with changes";
        else if(identified && (cardRide->stops.transferred || cardRide->choice.usual())){
            std::snprintf(name,sizeof(name),"%s%.25s",cardRide->stops.transferred?"Last: ":"Usual ",label);
            label=name;
        }
        id={0,trip.startUtc,0,UINT32_MAX,0,label};
    }
    return use(id);
}
template<class S> bool writeRide(S& store,const ridebook::RideMeter& end,badge::RideCheckpoint* checkpoint=nullptr){
    return withRideIdentity([&](ridebook::Identity id){
        bool ok=ridebook::saveRide(store,end,id,trip.pendingSequence)==ridebook::Save::Ok;
        if(checkpoint){id.sequence=trip.pendingSequence;if(!checkpoint->capture(end,id))checkpoint->size=0;}
        return ok;
    });
}
void flushJourney(){
    if(sdOnly && !replay.active())flightCardTick(millis(),rail && !tripped && !testOwns && bench.phase==badge::Bench::Idle,true);
}
bool archiveRide(const ridebook::RideMeter& end){
    if(replay.active())return bookmark && writeRide(bookmark->history,end);
    if(sdOnly)return withRideIdentity([&](ridebook::Identity id){return saved::save(end,id);});
    badge::Store store(true);return writeRide(store,end);
}
bool archiveWithoutFix(uint32_t now){
    if(!sdOnly || replay.active() || trip.started || !saved::index.visible)return true;
    ridebook::RideMeter empty;empty.elapsed_ms=now-saved::index.startTick;
    return archiveRide(empty);
}
void clearSource(uint32_t now){
    aheadMap::forget();
#ifdef H752_GNSS_LAB
    if(rail)interruptReceiverLab(now);
#endif
    tracker.reset();netTracker.reset();seat={};anchor={};radioTrack={};railFusion.reset();motion={};live={};trip={};measuredSpeed={};gpsClock={};zone={};
    probe={};picker={};sightings={};contender={};junctionAt=junctionUtc=0;junctionCount=-1;sky={};rxProbe.reset();lastRxQuality=-1;strip.reset();fixTicks={};rideEpochs={};batch={};nmea={};while(Serial1.available())Serial1.read();
    hasFix=netTrack=clockReported=detached=manualDirty=resumeCamera=false;lineVotes=netVotes=reverseCount=0;pendingLine=-3;
    current=-1;vectorBase=false;redraw=true;baudAt=now;scrollSheet.forget();rxWindow.reset(rxCounts());rxLink.changed();
}
bool switchLine(int line){if(sdOnly)return true;if(!regions.open(line,timetable,annual.p,annual.len))return false;timetable.otherName=otherStation;return true;}
void toggleReplay(uint32_t now){
    if(!replay.available())return;
    if(!replay.active()){
        auto mem=ps_malloc(sizeof(LiveBookmark));if(!mem)return;
        rideEpochs.finish(recordRide);
        flushJourney();
        bookmark=new(mem) LiveBookmark(now);
        if(!switchLine(-1)){bookmark->~LiveBookmark();free(bookmark);bookmark=nullptr;return;}
        if(sdOnly){
            bookmark->savedRide=std::move(cardRide);
            if(!allocateJourney()){
                cardRide=std::move(bookmark->savedRide);bookmark->~LiveBookmark();free(bookmark);bookmark=nullptr;return;
            }
            // The new ride is for playback. replay.start() runs below.
            cardRide->passage.audit=nullptr;
            if(bookmark->savedRide)bookmark->savedRide->gap();
            bookmark->savedNet=std::move(cardNet);
            awayFromGraph=awayFromTable=sawCentre=false;receiverCentre={};lastFix=0;
        }
        bookmark->ride.pause(now);clearSource(now);replay.start(now);
    }else{
        if(!bookmark || !switchLine(bookmark->line))return;
        saved::close();replay.stop();clearSource(now);auto& b=*bookmark;trip=b.ride;trip.wake(now,now-b.at);
        new(&tracker) decltype(tracker)(b.filter);new(&netTracker) decltype(netTracker)(b.net);
        anchor=b.tunnel;motion=b.lineMotion;live=b.location;measuredSpeed=b.speed;gpsClock=b.clock;zone=b.tz;sightings=b.historyFixes;seat=b.railSeat;
        if(sdOnly){
            cardRide=std::move(b.savedRide);cardNet=std::move(b.savedNet);
            awayFromGraph=b.graph;awayFromTable=b.table;
        }
        receiverCentre=b.centre;sawCentre=b.hadCentre;hasFix=b.fixed;netTrack=b.network;lastFix=b.last;b.~LiveBookmark();free(bookmark);bookmark=nullptr;
    }
    Serial.printf("GPS source=%s; real clock and ride log preserved\n",replay.active()?"replay":"receiver");
}
void startSaved(uint32_t now){
    if(!sdOnly || replay.active() || view!=View::History || !saved::playable())return;
    auto mem=ps_malloc(sizeof(badge::history::Tape));if(!mem)return;
    badge::MapBuf<badge::history::Tape> t(new(mem) badge::history::Tape);
    if(!t->open(saved::browser->h.sources,saved::browser->window))return;
    ui.load(true);toggleReplay(now);if(!replay.active())return;
    saved::tape=std::move(t);
    Serial.println("GPS source=saved inputs");
    selectView(nav.lastMap);
}
void playControl(badge::Target target,uint32_t now){
    if(!saved::tape)return;
    auto& t=*saved::tape;auto& c=t.clock;
    if(target.tap==badge::Tap::Player && target.i==2){
        toggleReplay(now);selectView(nav.lastMap);return;
    }
    if(target.tap==badge::Tap::Player && !target.i){
        if(!c.priming || c.error || c.finished){selectView(nav.lastMap);return;}
        c.skip=badge::history::Timeline::None;c.paused=false;redraw=true;return;
    }
    if(target.tap==badge::Tap::Menu){selectView(View::Menu);return;}
    if(target.tap==badge::Tap::Player && (c.finished || c.error)){
        clearSource(now);cardRide->reset();cardNet.reset();receiverCentre={};lastFix=0;
        awayFromGraph=awayFromTable=sawCentre=false;t.restart();selectView(nav.lastMap);
    }else badge::history::playKey(c,target);
    // Keep progress and Pause on screen while the reader catches up. Map
    // redraws would compete with the replay and timetable for SD reads.
    saved::status();redraw=true;
}
#include "power_off_device.inc"
void splitTrip(uint32_t now,bool save=true){
    now=rideNow(now);
    rideEpochs.finish(recordRide);
    flushJourney();
    bool had=trip.started || (!replay.active() && saved::index.visible);
    bool ok=(!save || archiveWithoutFix(now)) && trip.split(now,[&](const ridebook::RideMeter& end){return !save || archiveRide(end);});
    if(ok){if(!replay.active())saved::index.reset();
        if(cardRide && (sdOnly || !replay.active()))cardRide->reset();
        if(!replay.active())assist::tripReset(now);
        flightEvent(now,5,save?0:64);rideEpochs={};probe={};anchor={};radioTrack={};railFusion.reset();strip.reset();
        sightings.split(now);picker={};contender={};junctionAt=0;junctionUtc=sightings.last.utc;junctionCount=-1;motion={};seat={};}
    nav.saved(ok,had && save);Serial.printf("RIDE split=%s had_readings=%d save=%d\n",ok?"ok":"failed",had,save);
}
void scanTrains(uint32_t now,unsigned& sheet,bool first=false){
    if(sdOnly){cardPicker=true;++pickerEdition;sheet=0;return;}
    if(view==View::Trains){
        if(first)cardPicker=europeanTimes();
        if(cardPicker){++pickerEdition;sheet=0;return;}
    }
    ++pickerEdition;if(!triedEnds){triedEnds=true;auto p=book.serviceEnds();if(!ends.open(p.p,p.len))Serial.println("RIDE service endpoints unavailable");}
    picker.update(regions,book,annual.p,annual.len,ends,sightings,timetable,trip,now,sheet,first);
    junctionCount=picker.sections>1 && picker.complete?int(picker.list.total):-1;flightChoices(now,true);
}
bool adoptTrain(badge::NamedTrain train,uint32_t now,bool manual){
    const int cur=regions.active();auto key=train.key;
    if(key.run<0){
        if(!manual || !trip.useTrain(timetable,key,now))return false;
        if(radioTrack.line()==cur)ridebook::RailFusion::condition(timetable,trip,anchor,now,radioTrack,portals);
        junctionCount=-1;junctionUtc=0;strip.reset();flightEvent(now,4);return true;
    }
    if(train.line==cur && manual && trip.useTrain(timetable,key,now)){seat={};flightEvent(now,4);return true;}
    badge::FieldTrips::Table scratch;const ridebook::Timetable* tt=&timetable;
    if(train.line!=cur){if(!regions.inspect(train.line,scratch,annual.p,annual.len))return false;tt=&scratch.tt;}
    auto q=badge::JunctionPicker::query(regions,book,sightings,train.line,*tt,trip,now);
    auto list=tt->match(q.events,q.trail,q.p,q.native?trip.service:ridebook::Service{}, {},key);
    if(!q.p.utc || !list.includes || q.p.utc!=sightings.last.utc)return false;
    if(train.line!=cur){regions.use(train.line,std::move(scratch),timetable);timetable.otherName=otherStation;}
    auto& sight=sightings.last;trip.changeLine();trip.events=q.events;trip.trail=q.trail;trip.compared=q.p;
    if(!trip.inGap && trip.lastAt==sight.tick && now-sight.tick<=ridebook::RideMeter::MaxGap)trip.position=q.p;
    trip.service=list.service;trip.coast.remember(list);trip.searchAt=now;if(manual)trip.pin(key);
    anchor={q.p,sight.tick,0,0,sight.kmh/3.6f,sight.sigma};seat={};radioTrack={};railFusion.reset();motion={};strip.reset();
    if(sight.kmh>=0 && sight.kmh<3.6f)anchor.crossFix={sight.xy.x,sight.xy.y,q.p.chain,sight.sigma};
    live=badge::JunctionLog::locate(regions,book,train.line,sight);
    if(train.line>=0)motion.observe(train.line,live.s,live.lateral2,q.p.dir,sight.kmh/3.6f,std::isfinite(sight.kmh),sight.tick,150,sight.sigma);
    lineVotes=0;pendingLine=-3;if(!detached)redraw=true;
    if(manual)flightEvent(now,4);
    Serial.printf("RIDE junction %s section=%d train=%s observed_utc=%lu age_ms=%lu\n",manual?"picked":"suggestion",train.line,timetable.label(key.run),(unsigned long)q.p.utc,(unsigned long)(now-sight.tick));return true;
}
void junctionVote(uint32_t now){
    // Search on a new measurement, outside the paint loop. Two successive wins can move the automatic lens.
    if(!trip.started || !sightings.last.utc || junctionUtc==sightings.last.utc || now-sightings.last.tick>10000 || now-junctionAt<15000 ||
       view==View::Trains || trip.selected.run>=0 || trip.service.confirmed)return;
    junctionAt=now;junctionUtc=sightings.last.utc;int cur=regions.active();bool nearby=false;
    for(int i=-1;i<int(regions.count()) && !nearby;++i)nearby=i!=cur && badge::JunctionLog::locate(regions,book,i,sightings.last).s>=0;
    if(!nearby){junctionCount=-1;contender={};return;}
    unsigned page=0;scanTrains(now,page,true);auto r=picker.row(0);
    if(!picker.complete || !r || r->train.line==cur || r->rank==INT32_MAX || int64_t(r->rank)+75>=picker.homeRank ||
       (picker.row(1) && picker.row(1)->rank==r->rank)){contender={};return;}
    if(badge::sameTrain(contender,r->train)){adoptTrain(r->train,now,false);contender={};}else contender=r->train;
}
void junctionReport(uint32_t now){
    unsigned page=0;if(view!=View::Trains)scanTrains(now,page,true);
    Serial.printf("JUNCTION line=%d sections=%u matches=%u complete=%d fix_age_ms=%ld compared=%lu\n",regions.active(),picker.sections,picker.list.total,picker.complete,
        sightings.last.utc?long(now-sightings.last.tick):-1L,(unsigned long)trip.pickerPosition(now).utc);
    for(unsigned j=0;j<std::min(32u,picker.list.total);++j){auto r=picker.row(j);Serial.printf("CHOICE %u line=%d %s rank=%d to=%s\n",j,r->train.line,r->name,r->rank,r->route.to.name);}
}
#include "boarding_device.inc"
#if defined(H752_SEARCH_BENCH) || defined(H752_PACK_TRIAL)
#include "wide_probe.inc"
#endif
#ifdef H752_MOTION_BUILD
#include "motion_build.inc"
#endif
#ifdef H752_EUROPE
#include "usb_drive_device.inc"
#endif
#ifdef H752_ATLAS_PROFILE
#include "profile_atlas.inc"
#endif
void openTrainPicker(uint32_t now){
    pickerParent=view;selectView(View::Trains);scanTrains(now,nav.sheet,true);
    if(!cardPicker)picker.focusSuggestion(nav.sheet);
}
void connectionMode(uint32_t now){
    now=rideNow(now);
    rideEpochs.finish(recordRide);trip.connection(now,gpsClock.known?rideUtc(now):0);
    auto& j=*cardRide;j.changeMode(now);
    if(!replay.active())ecoPolicy.shock=0;
    if(cardNet)cardNet->reset();
    strip.reset();aheadMap::forget();detached=false;
    // Resume with the last actual observation at its original time. Keep
    // connection samples outside station matching and measured rail dwell.
    if(!j.connection.active && j.connection.haveReading)
        cardObserve(j.connection.latest,false,true,now);
    flightEvent(now,4,j.connection.active?64:96);
}
bool pickCardTrain(unsigned i,uint32_t now){
    now=rideNow(now);
    bool wasPinned=cardRide->manual;
    bool transfer=i==eur::CardJourney::ChangeRow;
    if(transfer && cardRide->connection.active){connectionMode(now);return true;}
    if(transfer)rideEpochs.finish(recordRide);
    if(!cardRide->select(i,now))return false;
    if(!replay.active())ecoPolicy.shock=0;
    if(transfer){strip.reset();flightEvent(now,4,32);}
    else if(wasPinned!=cardRide->manual)flightEvent(now,4);
    return true;
}
void apply(badge::Act action,uint32_t now){
    if(action==badge::Act::PowerOff){powerOff();return;}
    changedView();
    if(view==View::SetClock){
        if(replay.active())toggleReplay(now);
        stationSearch.settingsClock(zones,zone.display(),time(nullptr));return;
    }
    if(action==badge::Act::ToggleReplay){toggleReplay(now);return;}
    if(action==badge::Act::ToggleDensity){toggleDensity();return;}
#ifndef H752_EUROPE
    if(action==badge::Act::TestNext || action==badge::Act::TestSelect){
        restLater=false;
        if(testOwns){leaveTrial("Test paused. Resume when ready.");return;}
        if(action==badge::Act::TestNext){nav.sheet=(nav.sheet+1)%3;return;}
        if(nav.sheet%3==2)selectView(View::Settings);else startTrial(nav.sheet%3==1);
        return;
    }
#endif
    if(action==badge::Act::Save)splitTrip(now);
    else if(action==badge::Act::ListTrains){pickerParent=View::Trip;scanTrains(now,nav.sheet,true);}
    else if(action==badge::Act::PickTrain && cardPicker){if(pickCardTrain(nav.sheet,now))selectView(pickerParent);}
    else if(action==badge::Act::PickTrain && picker.select(nav.sheet,[&](badge::NamedTrain k){if(adoptTrain(k,now,true))return true;scanTrains(now,nav.sheet,true);return false;})){
        probe.report(now);selectView(pickerParent);
    }
    else if(action==badge::Act::Dim || action==badge::Act::Bright){
        if(light.step(action==badge::Act::Bright?1:-1,badge::saveLight)){
            analogWrite(11,light.duty());Serial.printf("LIGHT saved level=%u duty=%u\n",light.level,light.duty());}
    }
}
void mapInput(const badge::Contacts& contacts){
    if(!contacts.n){if(chartGesture.moving())manualDirty=true;chartGesture.end();touchMap=false;return;}
    if(splash || !badge::mapView(view) || !(sdOnly?sdTerrain.known:swiss.ready()) || current<0)return;
    // A second pinch can start before the first release redraw. Keep its original source.
    touchMap=true;
    bool manual=detached && manualView==view;auto camera=manual?manualPage:displayed;badge::Page moved;
    if(chartGesture.update(contacts,camera,moved,sdTerrain.bounds)){
        if(view==View::Endurance)selectView(View::Terrain);
        scrollSheet.capture(base,displayed,badge::MapRows-(twoRows?badge::TripRows:0),manual);
        if(!manual)Serial.println("MAP browse");
        detached=true;manualView=view;manualPage=moved;manualDirty=true;
    }
}
uint32_t cardPageAt=0;
void pickDisplayed(unsigned i,uint32_t now){
    auto shown=visiblePicks[i%5];nav.sheet=i;
    if(!i){selectView(pickerParent);return;}
    if(visibleCardPicker || cardPicker){
        if(visibleCardPicker && cardPicker && visibleEdition==pickerEdition && cardRide){
            if(pickCardTrain(i,now))selectView(pickerParent);
            else{nav.sheet=0;redraw=false;cardPageAt=now;}
        }
        return;
    }
    if(shown.line!=-2){if(adoptTrain(shown,now,true)){probe.report(now);selectView(pickerParent);}
        else scanTrains(now,nav.sheet,true);}
    else if(visibleEdition==pickerEdition)apply(badge::Act::PickTrain,now);
}
bool touchInput(uint32_t now){
    badge::Contacts c;while(ui.motion(c))mapInput(c);
    auto a=ui.take();if(a.kind==badge::UiAction::None)return false;
    redraw=true;
    if(a.from!=(splash?View::Sources:view))return true;
    if(a.kind==badge::UiAction::Home){
#ifdef H752_EUROPE
        if(badge::searchView(view))stationSearch.dir.close();
#endif
        nav.home();changedView();return true;
    }
    if(a.edits){stationSearch.edit(view,a.keys,a.edits);nav.sheet=0;return true;}
    if(view==View::SetClock && stationSearch.standalone){
        if(a.target.tap==badge::Tap::Menu)selectView(View::Settings);
        else if(a.target.tap==badge::Tap::Key && a.target.i==11){
            if(stationSearch.prefilled){selectView(View::Settings);return true;}
            auto utc=stationSearch.clockUTC(zones);
            if(!utc || !badge::setClockUs(int64_t(utc)*1000000)){stationSearch.error=true;return true;}
            gpsClock.known=rtc::pending=true;rtc::update(now);selectView(View::Settings);
        }else if(a.target.tap==badge::Tap::Key)stationSearch.key(view,a.target.i);
        return true;
    }
    if(badge::searchView(view) || a.target.tap==badge::Tap::Find){
        bool setting=view==View::SetClock;
        boardingInput(a.target,now);
        if(setting && gpsClock.known && view!=View::SetClock)rtc::pending=true;
        if(!replay.active())rtc::update(now);return true;
    }
    if(view==View::Playback && saved::tape){playControl(a.target,now);return true;}
    if(view==View::Calls){
        if(a.target.tap==badge::Tap::CallPage)openCalls(now,int(a.target.i)-1);
        else selectView(View::Trip);
        return true;
    }
#ifdef H752_EUROPE
    if(view==View::UsbDrive){
        if(a.target.tap==badge::Tap::UsbRead || a.target.tap==badge::Tap::UsbWrite)shareCard(a.target.tap==badge::Tap::UsbWrite);
        else selectView(View::Settings);
        return true;
    }
#endif
    if(a.kind==badge::UiAction::S3){
        if(view==View::Trains && a.duration<badge::Navigation::Hold){nav.sheet=a.target.i;changedView();}
        else if(view==View::Trains && a.target.tap==badge::Tap::Train)pickDisplayed(a.target.i,now);
#ifndef H752_EUROPE
        else if(view==View::BatteryTest && !testOwns && trialState!=0 && a.target.tap==badge::Tap::Menu){
            if(a.duration>=badge::Navigation::Hold)selectView(View::Settings);else{nav.sheet=2;changedView();}
        }
#endif
        else apply(nav.release(a.duration,now),now);
        return true;
    }
    auto t=a.target;
    Serial.printf("TOUCH tap=%u item=%u\n",unsigned(t.tap),t.i);
    using badge::Tap;switch(t.tap){
        case Tap::PhoneLeft:case Tap::PhoneRight:case Tap::PhoneAuto:case Tap::PhoneFix:assist::button(t);break;
        case Tap::Density:apply(nav.release(badge::Navigation::Hold,now),now);break;
        case Tap::Paths:++nav.sheet;changedView();break;
        case Tap::Follow:detached=manualDirty=false;redraw=true;Serial.println("MAP follow");break;
        case Tap::ReplayRide:startSaved(now);break;
        case Tap::Connection:
            if(cardRide && cardPicker && visibleCardPicker && visibleEdition==pickerEdition && !cardRide->connection.active){
                connectionMode(now);selectView(pickerParent);
            }
            break;
        case Tap::Calls:openCalls(now);break;
        case Tap::Picker:openTrainPicker(now);break;
        case Tap::Menu:
            if(view==View::Phone || view==View::BatteryTest || (view==View::Sources && !splash))selectView(View::Settings);
            else selectView(view==View::Trains && badge::mapView(pickerParent)?pickerParent:View::Menu);
            break;
        case Tap::Keep:selectView(View::Menu);break;
#ifndef H752_EUROPE
        case Tap::TestStop:leaveTrial("Test paused. Resume when ready.");break;
        case Tap::TestAwake:case Tap::TestSleep:startTrial(t.tap==Tap::TestSleep);break;
#endif
        case Tap::PowerOff:apply(badge::Act::PowerOff,now);break;
        case Tap::ResetOnly:if(view==View::Confirm && !nav.timeout(now))splitTrip(now,false);changedView();break;
        case Tap::Save:if(view==View::Confirm && !nav.timeout(now))apply(badge::Act::Save,now);break;
        case Tap::Row:nav.focus=badge::Choice(t.i);apply(nav.release(badge::Navigation::Hold,now),now);break;
        case Tap::Dim:case Tap::Bright:apply(t.tap==Tap::Dim?badge::Act::Dim:badge::Act::Bright,now);break;
        case Tap::Train:pickDisplayed(t.i,now);break;
        case Tap::Page:
            if(view==View::Trains){unsigned n=cardPicker?cardRide->rows():picker.list.rows(picker.pinned.run>=0);nav.sheet=(((nav.sheet%n)/5+1)*5<n)?((nav.sheet%n)/5+1)*5:0;}
            else ++nav.sheet;
            changedView();break;
        default:break;
    }
    return true;
}
bool sdChecked=false;uint32_t sdAt=0;
void checkCard(uint32_t now){
    if(!ready || testOwns || lowPower || !rail || bench.phase!=badge::Bench::Idle || h752::supply(battery)!=h752::Supply::Usb ||
       receiverBusy() || ui.waiting() || (sdChecked && now-sdAt<15000))return;
    sdChecked=true;sdAt=now;badge::card::probe();
}
#if defined(H752_ATLAS_PROFILE) && defined(H752_ACQUIRE_BENCH)
void acquisitionBench(unsigned mode);
#endif
// USB layout check. Copy the last accepted panel image under the UI lock,
// then release the lock before encoding any data for the serial console.
void exportPanel(){
    badge::MapBuf<uint8_t> pixels(static_cast<uint8_t*>(ps_malloc(field::Plane)));
    if(!pixels || !ui.settled(pixels.get(),view)){Serial.println("INK busy");return;}
    Serial.printf("INK view=%u bytes=%u crc=%08lx\n",unsigned(view),unsigned(field::Plane),
                  (unsigned long)ridebook::record_crc(pixels.get(),field::Plane));
    static constexpr char hex[]="0123456789abcdef";
    for(unsigned i=0;i<field::Plane;){
        char row[210];unsigned at=i,n=0;
        auto put=[&](uint8_t v){row[n++]=hex[v>>4];row[n++]=hex[v&15];};
        while(i<field::Plane && n<200){
            auto v=pixels.get()[i++];put(v);
            if(!v){unsigned run=1;while(i<field::Plane && !pixels.get()[i] && run<255){++i;++run;}put(run);}
        }
        row[n]=0;Serial.printf("INK %u %s\n",at,row);
    }
    Serial.println("INK end");
}
void input(uint32_t now){
    if(boot.sample(digitalRead(0)==LOW,now)){
#ifdef H752_ATLAS_PROFILE
        if(usbTest::window.ticket){usbTest::cancel();return;}
#endif
        if(view==View::Endurance){enduranceStop("boot");selectView(View::Terrain);}else sleepNow();
        return;
    }
    if(touchInput(now) || ui.waiting())return;
    if(nav.timeout(now))changedView();
    static badge::UsbInput usb;
    auto request=usb.poll(Serial,now);
    int command=request.key;
    // A real command can arrive before the first power poll on reconnect.
    if(command)Serial.setTxTimeoutMs(100);
#ifdef H752_ATLAS_PROFILE
    if(command==badge::UsbCommand::Endurance){usbTest::start(badge::UsbBattery::Sleep,0,request.value);return;}
    if(command==badge::UsbCommand::CardSleep){
        if(request.value==sdPark::Standby && (!rxLink.verified || rxProbe.family!=badge::ReceiverProbe::Casic)){
            Serial.println("USBBAT busy: waiting for CASIC");return;
        }
        usbTest::start(badge::UsbBattery::Sleep,request.value);return;
    }
    if(command==badge::UsbCommand::Battery){usbTest::start(request.value);return;}
    if(usbTest::window.ticket && command!='v' && command!='?' && command!='x' &&
       !(usbTest::window.mode==badge::UsbBattery::Series && command=='l'))return;
#endif
    switch(command){
#if defined(H752_SEARCH_BENCH) || defined(H752_PACK_TRIAL)
        case badge::UsbCommand::Windows:wideProbe(request.value);break;
        case badge::UsbCommand::Slices:wideProbe(6,true);break;
#ifdef H752_PACK_TRIAL
        case badge::UsbCommand::PackTrial:wideProbe(6,false,true);break;
#endif
#endif
#ifdef H752_WIDE_TRIAL
        case badge::UsbCommand::CacheCheck:assist::cacheProbe();break;
#endif
#ifdef H752_MOTION_BUILD
        case badge::UsbCommand::MotionBuild:motionBuild::command(request.value);break;
#endif
#ifndef H752_EUROPE
        case 'd':if(!testOwns)selectView(View::BatteryTest);break;
#endif
        case 'g':if(replay.active())toggleReplay(now);detached=false;selectView(View::Rail);break;
        case 'r':if(!testOwns)selectView(View::Trip);break;
        case 'M':if(!testOwns)selectView(View::History);break;
        case 'O':if(!testOwns && ready && h752::supply(battery)==h752::Supply::Usb){
            if(view==View::History)startSaved(now);
            else if(view==View::Playback)playControl({badge::Tap::Seek,6},now);
            else if(view==View::Trains && saved::tape && visibleCardPicker && visibleEdition==pickerEdition){
                if(cardRide->connection.active)pickDisplayed(eur::CardJourney::ChangeRow,now);
                else{connectionMode(now);selectView(pickerParent);}
            }else if(saved::tape)playControl({badge::Tap::Player,1},now);
        }break;
        case badge::UsbCommand::Import:
            if(ready && sdOnly && !testOwns && !replay.active() && view==View::History && h752::supply(battery)==h752::Supply::Usb){
                ui.load(true);saved::import(request.first/100,request.first%100,request.file,request.value);
                saved::browser.reset();selectView(View::History);
            }
            break;
        case 'X':if(ready && !testOwns && h752::supply(battery)==h752::Supply::Usb)exportPanel();break;
        case 'W':if(!testOwns && replay.active())openCalls(now);break;
        case 'u':if(!testOwns)selectView(View::Evidence);break;
        case 'U':if(!testOwns){toggleDensity();selectView(nav.lastMap);}break;
        case 'o':selectView(view==View::Overview?View::Rail:View::Overview);break;
        case 't':selectView(view==View::Terrain?View::Rail:View::Terrain);break;
        case 'w':if(!testOwns){selectView(nav.lastMap);toggleReplay(now);}break;
        case 'v':if(!testOwns){enduranceReport();rxReport(baud);storageReport();cadence.report();aheadMap::report();auto u=ui.timing();
            Serial.printf("SDUSE atlas=%u atlas_ms=%u bytes=%u hits=%u log=%u log_ms=%u psram_free=%u psram_largest=%u\n",
                unsigned(sdTerrain.starts),unsigned(sdTerrain.activeMs),unsigned(sdTerrain.readBytes),unsigned(sdTerrain.hits()),
                rideCard.starts,rideCard.activeMs,ESP.getFreePsram(),ESP.getMaxAllocPsram());
            rtc::report();assist::reportOrbits();assist::reportNight();
            Serial.printf("USBINPUT dropped=%u\n",unsigned(usb.dropped));
#ifdef H752_ATLAS_PROFILE
            usbTest::ecoRun.report();
            usbTest::reading.report();
            if(usbTest::reading.taken && usbTest::reading.step)Serial.println(sdPark::last);
#endif
            Serial.printf("PANEL view=%u frames=%lu ui_inputs=%lu ink_idle_ms=%ld page_submit_ms=%lu spinner_steps=%lu\n",
                unsigned(view),(unsigned long)screen.framesCompleted(),(unsigned long)u.inputs,(long)u.inkMs,(unsigned long)u.pageMs,(unsigned long)u.steps);}break;
        case 'i':selectView(view==View::Sources?View::Rail:View::Sources);break;
        case 'c':if(testOwns)break;manualClear=true;cardVisible=false;redraw=true;break;
#ifdef H752_ATLAS_PROFILE
        case 'S':if(!testOwns && !lowPower && !tripped && !replay.active() && view==View::Rail &&
                    rideMedia.synced && !rideMedia.errors && h752::supply(battery)==h752::Supply::Usb){
            sdSleep.arm(now);Serial.println("SDPINS armed for next battery BOOT sleep");
        }else Serial.println("SDPINS busy");
        break;
#endif
        case 'b':
#ifndef H752_EUROPE
            trialExport();printNap();
#endif
            enduranceReport();
#ifdef H752_ATLAS_PROFILE
            sdSleep.report();
#endif
            exportPower();break;
#if !defined(H752_EUROPE) || defined(H752_ATLAS_PROFILE)
        case 'B':if(!testOwns && trace && ready && battery.valid() && !tripped && !lowPower && battery.soc>=30 &&
                    !ecoActive && !replay.active() && rail && bench.phase==badge::Bench::Idle){
            selectView(View::Menu);bench.arm(now);Serial.println("BENCH armed: unplug USB within two minutes; leave menu open");
        }else Serial.println("BENCH busy");
        break;
        case 'x':
#ifdef H752_ATLAS_PROFILE
            sdSleep.armed=false;usbTest::cancel();
#endif
            stopBench();
#ifndef H752_EUROPE
            leaveTrial("Test paused. Resume when ready.");
#endif
            break;
#endif
#ifdef H752_EUROPE
        case badge::UsbCommand::DrivePage:
            if(!testOwns && view==View::Settings){nav.focus=badge::Choice::UsbDrive;selectView(View::UsbDrive);}
            break;
#ifdef H752_USB_PROBE
        case badge::UsbCommand::DriveProbe:shareCard(false,true);break;
#endif
#endif
        case 'p':selectView(View::Power);break; // open confirmation only
        case 'e':if(!testOwns)selectView(view==View::Endurance?View::Terrain:View::Endurance);break;
        case 'z':if(view==View::Endurance)selectView(View::Terrain);sleepNow(true);return; // three-second timer test; BOOT can also wake it
        case 'a':if(!testOwns)selectView(View::Settings);break;
        case 'h':if(!testOwns)selectView(View::Phone);break;
        // The panel checks pairing, consent and the request allowance.
        case 'Y':if(!testOwns && view==View::Phone && !badge::phone::radio::active &&
                     h752::supply(battery)==h752::Supply::Usb)
            assist::button({badge::Tap::PhoneFix,assist::panel.edition});
            break;
#ifndef H752_ATLAS_PROFILE
        case 'G':if(saved::tape && badge::mapView(view) && !ui.occupied())openTrainPicker(now);break;
#endif
        case 'm':nav.focus=badge::Choice::Rail;selectView(View::Menu);break;
        case 'j':badge::exportRides();break;
        case 'y':if(ready && !testOwns)junctionReport(now);break;
        case 's':checkCard(now);break;
#ifdef H752_ATLAS_PROFILE
#ifdef H752_ACQUIRE_BENCH
        case '!':acquisitionBench(request.value);return;
        case 'n':case 'N':{
            if(view!=View::Rail || testOwns || replay.active() || lowPower || tripped || !rail ||
               bench.phase!=badge::Bench::Idle || badge::phone::radio::active ||
               h752::supply(battery)!=h752::Supply::Usb || !rxLink.verified || !nmea.measuredGga ||
               millis()-nmea.lastGood>1500 || receiverBusy()){
                Serial.println("RXNAP busy");break;
            }
            uint32_t before=millis(),utc=nmea.ggaUtcMs;
            sleepNow(true,false,false,AcquisitionNapSeconds);
            skipStartupAid=command=='N';
            Serial.printf("RXNAP aid=%d before=%u utc_ms=%u power_ms=%u resume_ms=%u\n",
                          !skipStartupAid,before,utc,receiverAid.powered,unsigned(millis()));
            return;
        }
#endif
        case 'J':if(!testOwns && view==View::Phone && !badge::phone::radio::active &&
                     h752::supply(battery)==h752::Supply::Usb)
            assist::launch(assist::panel.linked?badge::phone::Sync:badge::phone::Pair);
            break;
        case '@':if(!testOwns && view==View::Settings && !replay.active() && h752::supply(battery)==h752::Supply::Usb){
            // Calibration fixture: ten digits of Unix UTC in the settings menu.
            uint32_t t=request.value;
            if(badge::PcfClock::valid(t) && badge::setClockUs(int64_t(t)*1000000)){
                gpsClock.known=rtc::pending=true;rtc::update(millis());
                Serial.println("CLOCK USB calibration");
            }
        }break;
        case 'q':if(!testOwns && view==View::Settings){
            nav.focus=badge::Choice::Clock;
            apply(nav.release(badge::Navigation::Hold,now),now);
        }break;
#ifdef H752_PAGE_CODECS
        case 'C':
#endif
        case '#':case 'R':case 'H':
        case 'D':case 'F':case 'P':case 'I':case 'E':case 'T':case 'V':profile::run(request);break;
        case 'G':{ // Exercise the real footer and row hit test only inside the isolated replay.
            if(!sdOnly || !replay.active() || !cardRide || ui.occupied() || !screen.isIdle())break;
            if(badge::mapView(view)){openTrainPicker(now);break;}
            if(view!=View::Trains || !visibleCardPicker || visibleEdition!=pickerEdition || nav.sheet)break;
            auto row=badge::hit(view,270,344,nav.sheet,cardRide->rows());
            if(row.tap!=badge::Tap::Train || row.i!=eur::CardJourney::ChangeRow)break;
            auto crc=profile::transferInk();auto elapsed=trip.elapsed(now);auto stops=cardRide->stops.n;
            pickDisplayed(row.i,now);
            Serial.printf("TRANSFER ink=%08lx map=%u auto=%u trip_ms=%lu kept=%u stops=%u fix=%u\n",
                (unsigned long)crc,unsigned(view==pickerParent),unsigned(!cardRide->manual && cardRide->stops.transferred),
                (unsigned long)elapsed,unsigned(trip.elapsed(now)==elapsed && cardRide->stops.n==stops),stops,unsigned(hasFix));
            break;
        }
#endif
        case 'Z':
        case 'A':{
            static unsigned zoomCheck=0;
            if(!ready || testOwns || ecoActive || bench.phase!=badge::Bench::Idle || lowPower || !rail ||
               tripped || receiverBusy() || replay.active() || ui.occupied() || h752::supply(battery)!=h752::Supply::Usb){
                Serial.println("SDCHECK busy");break;}
            ui.load(true);redraw=true;
            if(command=='Z'?previewZoom(manualPage,zoomCheck):previewAtlas(manualPage)){
                if(command=='Z')++zoomCheck;
                selectView(View::Rail);manualView=view;detached=manualDirty=true;
            }
            break;}
        case 'l':if(ready && !testOwns){
            if(rail && !tripped && !lowPower && !replay.active() && !receiverBusy() &&
               bench.phase==badge::Bench::Idle && h752::supply(battery)==h752::Supply::Usb)
                flightCardTick(millis(),true,true);
            flightStatus(false);
        }break;
        case 'L':if(ready && !testOwns && !replay.active() && h752::supply(battery)==h752::Supply::Usb)flightStatus(true);break;
        case 'f':Serial.println("INNOV history begin");fusionLog.each(printInnovation);Serial.println("INNOV history end");break;
        case 'k':
            exportSky();receiverReport();
            if(cardRide){
                auto stats=[](const char* source,const ridebook::SurfaceReception& r){
                    Serial.printf("RECEPTION source=%s ms=%lu open_surveys=%.2f effective_signals=%.2f\n",
                        source,(unsigned long)r.at,r.looks,r.signals);
                };
                stats("badge",cardRide->radio.surface());stats("phone",cardRide->phoneRadio.surface());
            }
            break;
#ifdef H752_GNSS_LAB
        case 'Q':labEvent(rangeLab,"status");break;
#endif
        case 'K':if(!receiverBusy() && !testOwns && !replay.active() && !lowPower && rail && nmea.good && now-nmea.lastGood<3000 &&
                    (!rxProbe.tried || now-lastPoll>=3000)){
                lastPoll=now;rxProbe.poll([](const uint8_t* d,size_t n){Serial1.write(d,n);});Serial.println("RX read-only poll sent");
            }break;
        case '?':powerReport();if(!testOwns){gnssReport(now);receiverReport();}probe.report(now);
#ifndef H752_EUROPE
            Serial.printf("BENCH ready_storage=%u heap_free=%u psram_free=%u\n",trialStore.room(),ESP.getFreeHeap(),ESP.getFreePsram());
#endif
            break;
    }
}
// Only the state that preceded this measurement can predict it. A late
// cache sample still enters fusion, even when its old prior is unavailable.
void checkPrediction(const badge::RideReading& r){
    if(replay.active() || !cardRide || !cardRide->currentLeg(r.tick) ||
       (ecoPolicy.measured && int32_t(r.tick-ecoPolicy.fixAt)<0))return;
    if(timedPath()){
        auto& b=cardRide->passage.active();auto& j=b.trip;
        if((b.anchor.fix.utc && int32_t(r.tick-b.anchor.at)<0) ||
           (j.joint.at && int32_t(r.tick-j.joint.at)<0) ||
           (j.fromCall() && int32_t(r.tick-j.hint.at)<0))return;
    }
    auto prior=positionAt(r.tick);
    ecoPolicy.note(r.tick,badge::phone::surprise(prior,r.raw,r.sigma,r.kmh/3.6f));
}
void recordRide(const badge::RideReading& r){
    flightFix(r);int line=regions.active();bool surprise=false;
    if(sdOnly){
        checkPrediction(r);
        if(!cardRide || !cardRide->connection.active)r.record(timetable,trip,line,nullptr);
        cardObserve(r,false);
        if(!replay.active())ecoPolicy.observe(r.tick,r.sigma,line,-1,NAN,!r.fromPhone);
        return;
    }
    // Score the incoming measurement against the forecast made WITHOUT it. The recorder, anchor
    // and service selection still describe the preceding epoch here.
    if(!replay.active() && r.line==line && r.aligned && r.loc.s>=0 && std::isfinite(r.sigma) && anchor.fix.utc && r.utc>anchor.fix.utc &&
       std::abs(int64_t(r.utc)-anchor.fix.utc-int64_t((r.tick-anchor.at)/1000))<=2){
        auto prior=railFusion.at(timetable,trip,anchor,r.tick);auto obs=ridebook::innovation(prior,r.loc.s,r.sigma,r.loc.dir,r.kmh/3.6f);
        surprise=obs.ok && (fabsf(obs.positionZ)>=3 || fabsf(obs.speedZ)>=3 || fabsf(obs.paceZ)>=3);
        fusionLog.add({r.tick,r.tick-anchor.at,line,trip.displayTrain().run,prior.point.platform,r.kmh/3.6f,
            prior.point.speed,prior.point.scheduleMps,obs},printInnovation);
    }
    if(!replay.active())ecoPolicy.observe(r.tick,r.sigma,r.line,r.aligned?r.loc.s:-1,surprise);
    float planChain=NAN;
    if(r.line==line && anchor.fix.utc && r.tick-anchor.at>3000 && !seat.independent() && trip.displayTrain().run>=0){
        auto prior=railFusion.at(timetable,trip,anchor,r.tick);if(prior.point.ok)planChain=prior.point.chain;}
    unsigned eventCount=trip.events.n;uint32_t prevEvent=eventCount?trip.events.items[eventCount-1].utc:0,version=trip.revision;
    r.record(timetable,trip,line,&places);if(trip.revision!=version){flightChoices(r.tick,false);flightStation(r.tick,eventCount,prevEvent);}
    if(r.line==line && std::isfinite(r.sigma) && r.sigma>=0){
        auto graph=netTrack?netTracker.predict(r.tick*.001f):tracker.predict(r.tick*.001f);ridebook::Visit stopped;
        cardObserve(r,graph.edge>=0 && field::norm(graph.p-r.raw)<=400);
        bool at=trip.meter.current_stop(stopped) && trip.place.id==stopped.station && trip.lastAt==r.tick;
        seat.observe(r.tick,r.raw,r.course,r.kmh,r.sigma,line,r.loc,graph,netTrack?netTracker.nearestMetres:tracker.nearestMetres,
            at,trip.selected.run>=0 || trip.service.confirmed,lineLength(line),planChain,
            [&](float s,int d,float v,field::State k){return linePose(line,s,d,v,k);},
            [&](const badge::RailBand& band){return line<0?book.band(band):regions.band(line,band);});}
    if(r.utc && trip.started && r.line==line && std::isfinite(r.sigma)){badge::RailSight sight{r.utc,r.tick,r.raw,r.course,r.kmh,r.sigma,trip.lastAt==r.tick?trip.place.id:0u};
        bool usable=badge::JunctionLog::locate(regions,book,line,sight).s>=0;
        for(int i=-1;!usable && i<int(regions.count());++i)usable=i!=line && badge::JunctionLog::locate(regions,book,i,sight).s>=0;
        if(usable)sightings.add(sight);
        sightings.stationEvents(trip.events,places);}
    float v=NAN;
    if(line>=0 && motion.line==line && motion.at==r.tick)v=motion.mps;
    else if(line<0 && !netTrack && std::isfinite(r.kmh)){
        auto p=tracker.predict(r.tick*.001f);if(p.state==field::Tracked)v=p.v;
    }
    auto previous=anchor;
    if(line>=0 || !netTrack || trip.bound())badge::anchorRide(anchor,r,timetable,trip,line,&places,v);
    else anchor={};
    if(line>=0 && r.line==line && trip.bound() && (trip.selected.run>=0 || !seat.atStation())){
        auto q=timetable.plan(trip.reference());
        auto sample=regions.on(line,r.raw,r.course,r.kmh/3.6f,0,400,q);
        badge::serviceAnchor(anchor,previous,r,q,sample.loc);
        stationLead.observe(swiss,regions,line,q,r,sample.loc,anchor);
    }
    if(anchor.at==r.tick && anchor.fix.utc==r.utc && r.kmh>=0 && r.kmh<3.6f)
        anchor.crossFix={r.raw.x,r.raw.y,anchor.measured(),r.sigma};
}
void observeFix(const badge::NavFix& r,uint32_t now,bool fromPhone,uint32_t request=0){
    auto raw=book.project(r.lon,r.lat);
    if(!fromPhone)flightVerify(r,now,raw);
    resumeCamera=false;
    float angle=r.course*(PI/180);field::V unit=r.hasCourse?field::V{sinf(angle),cosf(angle)}:field::V{};
    auto dir=unit*r.speed;
    if(replay.active() && r.unixSeconds){gpsClock.known=true;zone.fix(zones.locate(r.lat,r.lon),r.unixSeconds);}
    else if(!fromPhone && r.unixSeconds && gpsClock.observe(r.unixSeconds,r.utc,now,millis(),badge::clockUs,[](int64_t us){
        if(!badge::setClockUs(us))return false;
        rtc::pending=true;return true;
    })){
        bool changed=zone.fix(zones.locate(r.lat,r.lon),r.unixSeconds);
        if(!clockReported || changed){rtc::pending=true;rtc::update(millis());clockReported=true;auto utc=time(nullptr);char local[6];
            gpsClock.format(local,utc,zones.offset(zone.id,utc));Serial.printf("CLOCK GPS local=%s zone=%s\n",local,zones.name(zone.id));}
    }
    measuredSpeed.observe(r,now);
    receiverCentre=raw;sawCentre=true;
    if(!replay.active())lastRadius=r.sigma;
    if(sdOnly){
        auto reading=badge::rideReading(r,now,raw,{},regions.active());reading.course=unit;reading.fromPhone=fromPhone;reading.request=request;
        if(fromPhone){
            zone.fix(zones.locate(r.lat,r.lon),r.unixSeconds);
            // Phone solutions are complete. Keep RMC/GGA coalescing local
            // to the badge, even for an identical UTC time of day.
            rideEpochs.finish(recordRide);recordRide(reading);
        }else rideEpochs.push(reading,recordRide);
        lastFix=now;if(!hasFix)redraw=true;hasFix=true;return;
    }
    auto pilot=book.locate({raw,unit,r.speed,-1,field::Free},live.dir,netTrack?180:350);
    int prior=regions.active(),wanted=prior;
    field::Fix fix{now*.001f,raw,dir,r.sigma,r.hasSpeed,r.hasSpeed?r.speed:-1};
    bool updated=netTrack;
    if(updated)netTracker.update(fix);
    auto here=regions.on(prior,raw,unit,r.speed,0,r.speed<=2?260:175);
    badge::OnLine supported;
    if(updated && r.hasSpeed && r.hasCourse && std::isfinite(r.sigma) && netTracker.acceptedRail(fix.t) &&
       (here.line<0 || here.loc.lateral2>45*45))
        supported=regions.supported(prior,raw,unit,r.speed,netTracker.predict(fix.t));
    if(supported.line==prior && prior>=0)here=supported;
    // A nearby parallel line is a proposal for a different service. Keep
    // the current table while the selected train can explain the position.
    bool pinnedHere=trip.bound() && (trip.selected.run>=0 || !seat.atStation()) && prior>=0 &&
        regions.on(prior,raw,unit,r.speed,0,400,timetable.plan(trip.reference())).line>=0;
    if(!pinnedHere && !(prior<0 && pilot.s>=0) && !(here.line>=0 && here.cost<75*75)){
        auto nearest=supported.line>=0?supported:regions.nearest(raw,unit,r.speed);
        wanted=badge::observedLine(prior,pilot,here,nearest);
    }
    if(wanted==prior){lineVotes=0;pendingLine=-3;}
    else{
        if(wanted!=pendingLine){pendingLine=wanted;lineVotes=0;voteAt=now-300;}
        if(now-voteAt>=300){++lineVotes;voteAt=now;}
        if((!hasFix || lineVotes>=2) && (trip.selected.run<0 || now-throughAt>=3000)){
            throughAt=now;
            auto next=supported.line==wanted?supported:regions.on(wanted,raw,unit,r.speed,0,r.speed<=2?260:175);
            auto loc=wanted<0?pilot:next.loc;
            if((trip.selected.run<0 || (loc.s>=0 && loc.lateral2<=100*100)) &&
               badge::followSection(regions,timetable,trip,places,wanted,{r.unixSeconds,loc.s,loc.dir},annual.p,annual.len)){
                timetable.otherName=otherStation;here=next;radioTrack={};anchor={};railFusion.reset();strip.reset();
                probe={};contender={};junctionCount=-1;lineVotes=0;pendingLine=-3;
                Serial.printf("RIDE field line=%d %s stations=%u\n",wanted,regions.title(wanted),timetable.stations);
                if(!detached)redraw=true;
            }
        }
    }
    bool regional=regions.active()>=0;
    auto observation=regional?here.loc:badge::pilotLocation(book,r,raw,unit);
    bool wantNet=swiss.ready() && (regional || pilot.s<0);
    if(wantNet==netTrack)netVotes=0;
    else if(!hasFix || ++netVotes>=2){netTrack=wantNet;netVotes=0;tracker.reset();netTracker.reset();if(!detached)redraw=true;}
    if(!netTrack)tracker.update(fix);
    else if(!updated)netTracker.update(fix);
    auto matched=netTrack?netTracker.predict(fix.t):tracker.predict(fix.t);fixCorrection=field::norm(matched.p-raw);
    auto loc=regional?here.loc:netTrack?badge::Location{}:book.locate(matched,live.dir);
    if(regional)motion.observe(regions.active(),here.loc.s,here.loc.lateral2,here.loc.dir,r.speed,r.hasSpeed,now,150,r.sigma);
    else motion={};
    auto reading=badge::rideReading(r,now,raw,observation,regions.active());reading.course=unit;
    if(regional && !reading.aligned && supported.line==regions.active())
        reading.coarse=sqrtf(observation.lateral2+r.sigma*r.sigma);
    if(netTrack)reading.filtered(netTracker,matched);else reading.filtered(tracker,matched);
    rideEpochs.push(reading,recordRide);
    probe.note(now);
    if(!hasFix || loc.dir==live.dir){reverseCount=0;}
    else if(++reverseCount<2)loc.dir=live.dir;
    else{reverseCount=0;redraw=true;}
    live=loc;lastFix=now;if(!hasFix)redraw=true;hasFix=true;
}
// Drain the same UART during startup. The normal batch delivers fixes after the map is ready.
void drainReceiver(uint32_t now){
    badge::NavFix r;auto bytes=nmea.bytes,good=nmea.good;
    if(!rxWindow.seen)rxWindow.reset(rxCounts());
    while(Serial1.available()){
        auto c=uint8_t(Serial1.read());if(rxProbe.byte(c,now,[&](auto round,auto part,auto* p,auto n){
            return testOwns?0u:flightRaw(now,round,part,p,n); })){++nmea.bytes;continue;}
        auto before=nmea.gga;bool published=nmea.feed(char(c),now,r,&sky);if(published)batch.push(r);
        // A slow redraw or USB reconnect can queue several complete
        // seconds. Audit each sentence before a second GGA hides the pair.
        if(c=='\n')rxWindow.received(now,rxCounts());
#ifdef H752_GNSS_LAB
        if(published && r.unixSeconds){labRmc=r.utc;labRmcAt=now;}
        if(before!=nmea.gga || published){bool measured=nmea.measuredGga && nmea.used>=3;
            if(before!=nmea.gga)rangeLab.gga(measured);
            if(measured && labRmc!=UINT32_MAX && labRmc==nmea.ggaUtcMs && now-labRmcAt<=1500)rangeLab.fix(now,labRmc);}
#endif
        if(nmea.gga!=before && nmea.quality!=lastRxQuality){
            lastRxQuality=nmea.quality;
            Serial.printf("RFEDGE ms=%lu utc_ms=%ld epoch=%lu q=%d used=%d splash=%d\n",(unsigned long)now,
                nmea.ggaUtcMs==UINT32_MAX?-1L:long(nmea.ggaUtcMs),(unsigned long)nmea.gga,nmea.quality,nmea.used,splash);
        }
    }
    if(bytes!=nmea.bytes){
        rxLink.lastByte=now;
        if(good!=nmea.good && !rxLink.verified){
            rxLink.verified=true;
            Serial.printf("RXLINK valid baud=%d ms=%u\n",baud,now);
        }
        rxWindow.received(now,rxCounts());
    }
}
void receiverRate(uint32_t now){
    bool busy=receiverBusy();
#ifdef H752_GNSS_LAB
    // A restore cookie can survive reboot with the UART still at the fast rate.
    // Listen at each rate until we identify the receiver and can restore it.
    if(!rangeLab.active() && rxProbe.family==badge::ReceiverProbe::Unidentified)busy=false;
#endif
    if(busy)return;
    int target=baud;
    if(rxLink.search(now,baudAt,nmea.lastGood))target=badge::ReceiverLink::next(baud);
    else if(sdOnly && bench.phase==badge::Bench::Idle && !Serial1.available() &&
            rxLink.request(baud,rxProbe.family==badge::ReceiverProbe::Casic,now,nmea.lastGood)){
        // One volatile CASIC command per supply cycle. Preserve every sentence rate.
        rxLink.attempted=true;Serial1.print("$PCAS01,5*19\r\n");Serial1.flush(true);
        target=badge::ReceiverLink::Fast;
    }
    if(target==baud)return;
    rxReport(baud);Serial.printf("RXLINK listen baud=%d ms=%u\n",target,now);
    Serial1.updateBaudRate(target);baud=target;baudAt=millis();
    rxProbe.reset();nmea.restartSentence();rxLink.changed();rxWindow.reset(rxCounts());
}
void bootRadioStage(const char* stage){
    if(rail && !lowPower)drainReceiver(millis());
    Serial.printf("RFBOOT %s ms=%lu gga=%lu\n",stage,(unsigned long)millis(),(unsigned long)nmea.gga);
}
void throughTick(uint32_t now){
    static uint32_t checked=0;
    if(!trip.hint.onward.n || !trip.fromCall() || now-checked<1000 || ui.waiting())return;
    checked=now;
    auto estimate=railFusion.at(timetable,trip,anchor,now);
    if(!badge::through::advance(regions,timetable,trip,&estimate))return;
    throughAt=now;seat={};motion={};live={};anchor={};radioTrack={};railFusion.reset();strip.reset();
    probe={};contender={};junctionCount=-1;pendingLine=-3;lineVotes=0;redraw=true;
}
#include "journey_input_device.inc"
void gps(uint32_t now){
    badge::NavFix r;
    if(replay.active()){
        while(Serial1.available())Serial1.read();
        if(saved::tape){saved::pump(now);return;}
        if(replay.ended(now)){
            if(!trip.split(now,archiveRide) || !switchLine(-1))return;
            if(sdOnly){cardRide->reset();cardNet.reset();awayFromGraph=awayFromTable=sawCentre=false;}
            clearSource(now);replay.start(now);Serial.println("GPS replay restarted");
        }
        replay.poll(now,nmea,batch);
    }else{
        if(lowPower || !rail)return;
        drainReceiver(now);
        receiverRate(now);
        if(baud==badge::ReceiverLink::Fast && rxLink.verified)rxWindow.room(now);
#ifdef H752_GNSS_LAB
        labTick(now);
#else
        bool enabled=!ecoActive && rideMedia.room() && bench.phase==badge::Bench::Idle &&
            rxProbe.family!=badge::ReceiverProbe::Ublox && nmea.gga && now-nmea.lastGood<(rxProbe.survey.busy()?6500u:3000u) && (!rxProbe.tried || now-lastPoll>=4000);
        rxProbe.survey.tick(now,enabled,nmea.quality>=1 && nmea.quality<=5,
            [](const uint8_t* b,size_t n){Serial1.write(b,n);},
            [&](const badge::CasicSample& s,bool ack){flightNav(now,s,ack);},badge::RawFlight::room(rideMedia));
#endif
    }
    if(nmea.pull(now,r))batch.push(r);
    batch.deliver(now,fixTicks,[](const badge::NavFix& f,uint32_t tick){observeFix(f,tick,false);});
}
badge::HitPage hitPage(){
    badge::HitPage p;p.view=splash?View::Sources:view;p.focus=nav.focus;p.sheet=nav.sheet;p.edition=pickerEdition;
    p.allowSearch=!replay.active() && (sdOnly || !cardPicker);
    if(badge::searchView(view))p.rows=stationSearch.count(view);
    if(view==View::History)p.rows=!replay.active() && saved::playable();
    if(view==View::Trip)p.rows=europeanTimes() && cardRide->hasCalls();
    if(view==View::Calls)p.rows=calls.buttons();
    if(view==View::Phone)p.rows=assist::panel.edition;
    if(view==View::Evidence)p.rows=evidence.density.n;
    if(view==View::Trains)p.rows=cardPicker?cardRide->rows():picker.list.rows(picker.pinned.run>=0);
    p.extra=view==View::Trains?cardPicker && cardRide && !cardRide->connection.active:twoRows;p.canDrag=badge::mapView(p.view) && (sdOnly?sdTerrain.known:swiss.ready()) && current>=0;p.manual=detached && manualView==view;
    p.testing=testOwns;p.canOff=offDrawn==badge::OffPage::Battery;
#ifdef H752_EUROPE
    p.canStart=view==View::UsbDrive && driveDrawn==DrivePage::Ready;
#else
    p.canStart=trialState==0;
#endif
    return p;
}
void clearComplete(){
    ++work.clears;refresh.reset(millis());Serial.printf("PANEL full clear + repaint (%s)\n",manualClear?"manual":"activity");
    refreshDue=manualClear=false;
}
void present(uint32_t now,bool settle){
    int target=splash?-1-int(View::Sources):badge::mapView(view)?(vectorBase?vectorTarget:current):-1-int(view);
    refreshDue|=refresh.due(now,target);
    auto page=hitPage();auto result=ui.publish(frame,page,!sdTerrain.service && (manualClear || refreshDue),settle);
    if(result.cleared)clearComplete();
    retryPage=!result.painted;if(retryPage)return;
    ++work.paints;
    if(view==View::Trains){visibleEdition=pickerEdition;visibleCardPicker=cardPicker;
        if(cardPicker)return;
        unsigned baseRow=picker.offset(),first=(page.sheet%page.rows)/5*5;
        for(unsigned j=0;j<5;++j){unsigned i=first+j;visiblePicks[j]={};
            if(i && i<baseRow)visiblePicks[j]={regions.active(),{}};
            if(i>=baseRow && i-baseRow<picker.list.n){auto r=picker.row(picker.list.items[i-baseRow].key.run);if(r)visiblePicks[j]=r->train;}}}
}
void show(uint32_t now){
    const auto modelNow=rideNow(now);
    // Short openings go straight to the map. Publish the regular controls
    // on long ones so the panel can accept Pause and Stop during the lead-in.
    if(saved::tape && saved::tape->clock.priming && badge::mapView(view) &&
       !saved::tape->clock.error && !saved::tape->clock.finished){
        if(!saved::tape->clock.showOpening(now))return;
        selectView(View::Playback);
    }
    if(splash || view==View::Sources){
        if(!cardVisible){
            ui.load(false);
            if(!book.sources(frame)){badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};badge::header(ink,"Sources unavailable");}
            present(now,true);cardAt=millis();cardVisible=true;redraw=false;
        }
        // Count from ink convergence. Receiver acquisition continues during the splash.
        if(!splash || millis()-cardAt<5500 || ui.occupied())return;
        bootRadioStage("splash-to-map");selectView(View::Rail);
    }
#ifndef H752_EUROPE
    if(view==View::BatteryTest){trialShow(now);return;}
#endif
    if(view==View::Power && offDrawn!=offState())redraw=true;
#ifdef H752_EUROPE
    if(view!=View::UsbDrive)driveFailed=false;
    else if(driveDrawn!=driveState())redraw=true;
#endif
    if(!badge::mapView(view)){
        if(view==View::Trains && !cardPicker && !ui.occupied() && picker.due(trip,sightings,now)){
            ui.load(false);scanTrains(now,nav.sheet);redraw=true;}
        if(!redraw && ((view!=View::Trip && view!=View::Calls && view!=View::Evidence && view!=View::Playback) || now-tripDrawAt<1000))return;
        badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};
        if(badge::searchView(view))stationSearch.paint(ink,view,nav.sheet);
        else if(view==View::Calls && cardRide)calls.paint(ink,*cardRide,zones,modelNow);
        else if(view==View::Phone)assist::panel.paint(ink);
        else if(badge::menuView(view))badge::drawMenu(ink,nav.focus,light.level,replay.active(),bool(saved::tape));
        else if(view==View::Trains && cardPicker)drawCardPicker(ink);
        else if(view==View::Trains){
            badge::drawTrains(ink,timetable,picker.list,nav.sheet,picker.pinned,
                !timetable.stations?"Timetable unavailable.":trip.lastUtc && !timetable.covers(trip.lastUtc)?"Outside timetable dates.":
                picker.available?"No service fits the ride log yet.":"Waiting for a dated GPS fix on the railway.",badge::mapView(pickerParent),!picker.fresh,picker.typical,ends,
                [](ridebook::RunKey k,const char*& name){auto r=picker.ink(k);name=r.title;return r.route;},picker.complete,!replay.active());
        }
        else if(view==View::Evidence){
            auto s=positionAt(modelNow);inspectPosition(s,modelNow);
            auto* b=s.queried && s.axes.trace && timedPath()?&cardRide->passage.active():nullptr;
            badge::drawEvidence(ink,evidence,b?b->trip:trip,b?b->tt:timetable,modelNow,nav.sheet,densityEnabled,b?cardRide->radio.count():radioTrack.count(),nmea.used,nmea.view);
            if(redraw)Serial.printf("BELIEF page paths=%u source=%s\n",evidence.density.n,evidence.source);
        }
        else if(view==View::Power){offDrawn=offState();badge::drawPower(ink,offDrawn);}
#ifdef H752_EUROPE
        else if(view==View::UsbDrive){driveDrawn=driveState();badge::drawDrive(ink,driveDrawn);}
#endif
        else if(view==View::Confirm){
            bool card=europeanTimes();
            badge::drawConfirm(ink,trip,timetable,modelNow,card?cardRide->choice.label:nullptr,card?&cardRide->stops:nullptr);
        }
        else if(view==View::Playback && saved::tape)saved::controls(ink);
        else if(view==View::History && sdOnly && !replay.active())saved::history(ink,nav.sheet);
        else if(view==View::History){ridebook::SavedRide ride;
            if(replay.active())ridebook::readHistory(bookmark->history,nav.sheet,ride);
            else{badge::Store store(false);ridebook::readHistory(store,nav.sheet,ride);}badge::drawSaved(ink,ride,timetable);}
        else if(europeanTimes()){
            char line[66];cardRide->footer(line,zones,modelNow);
            badge::drawTrip(ink,trip,timetable,modelNow,nav.notice,nav.sheet,line,cardRide->choice.label,cardRide->manual,
                &cardRide->stops,cardRide->hasCalls(),cardRide->connection.elapsed(modelNow),cardRide->connection.active);
        }else badge::drawTrip(ink,trip,timetable,now,nav.notice,nav.sheet);
        if(redraw || memcmp(frame,base,field::Plane)){
            present(now);memcpy(base,frame,field::Plane);
        }
        tripDrawAt=now;redraw=false;return;
    }
    cadence.begin();
    auto sample=[&](uint32_t at){
        uint32_t start=micros();auto result=positionAt(rideNow(at));cadence.span(cadence.model,start);return result;
    };
    uint32_t snapshot=now;
    auto solution=sample(now);bool waiting=!solution.visible(),gap=modelNow-lastFix>3000,regional=regions.active()>=0;
    auto p=solution.pose;auto loc=solution.loc;auto model=solution.train.point;
    bool cardTimes=europeanTimes();unsigned cardRevision=cardTimes?cardRide->revision+1:0;
    if(redraw || cardRevision!=printedRide || trip.revision!=stripVersion || now-stripAt>=1000){
        if(cardTimes)cardRide->footer(tripLine,zones,modelNow,solution.axes.onFoot);
        else strip.format(tripLine,trip,timetable,now,model.ok?&model:nullptr,junctionCount);
        stripAt=now;stripVersion=trip.revision;
    }
    if(redraw || now-clockAt>=750){
        auto utc=rideUtc(now);
        int local=timedPath()?cardRide->passage.localZone(zones,zone,utc,solution,!hasFix || gap):zone.display();
        gpsClock.format(clockLine,utc,local<0?0:zones.offset(local,utc));clockAt=now;
    }
    bool extra=(trip.selected.run>=0 || solution.scheduleOnly || cardTimes || (!seat.atStation() && (!netTrack || regional || junctionCount>0))) && *tripLine;
    bool terrain=view==View::Terrain || view==View::Endurance,manual=detached && manualView==view;
    bool reframe=!vectorBase;badge::Page camera=displayed;
    if(manual){
        reframe|=manualDirty && (!chartGesture.moving() || now-vectorAt>=32);
        if(reframe || redraw)camera=manualPage;
    }else if(sdOnly && view==View::Overview && sdTerrain.known){
        camera=sdTerrain.bounds.overview(waiting?field::Pose{}:p,vectorBase && !redraw?&displayed:nullptr);
        reframe|=camera.scale!=displayed.scale || camera.x!=displayed.x || camera.y!=displayed.y ||
                 camera.ux!=displayed.ux || camera.uy!=displayed.uy;
    }else if(!lowPower && (((sdOnly || timedPath()) && !waiting) || (hasFix && sawCentre && (sdOnly || europeanTrack() || timedPath())))){
        auto at=waiting?receiverCentre:p.p;auto uv=camera.pixel(at);
        bool crossing=badge::followMargin(uv)<0;
        if(redraw || reframe || waiting!=printedWaiting || crossing){
            if(view==View::Overview || waiting)camera={int32_t(lroundf(at.x)),int32_t(lroundf(at.y)),
                view==View::Overview?220.f:terrain?40.f:4.f,0,1,0,0,0,0};
            else{
                field::Pose ahead;bool ok=cardAhead(ahead,modelNow);
                camera=badge::followPage(p,ok?ahead.p:p.p,terrain,vectorBase && camera.scale<100?&displayed:nullptr);
                if(sdOnly && crossing && !reframe && !printedWaiting && view!=View::Endurance)
                    aheadMap::turn(now,p.p,camera);
            }
            reframe=true;
        }
    }else if(waiting || view==View::Overview || lowPower){
        auto next=!waiting && p.p.y < -145000?badge::rivieraPage():badge::countryPage();
        reframe|=next.scale!=camera.scale || next.x!=camera.x;camera=next;
    }else{
        auto uv=camera.pixel(p.p);
        if((redraw && !resumeCamera) || reframe || (!touchMap && badge::followMargin(uv)<0)){
            auto ahead=regional && loc.s>=0 && loc.dir?regions.pose(regions.active(),loc.s+loc.dir*p.v*25,loc.dir,p.v,field::Coasting).p:
                !netTrack && loc.s>=0?book.routePose(loc.s+loc.dir*p.v*25,loc.dir,p.v,field::Coasting).p:netTracker.predict(now*.001f+25).p;
            camera=badge::followPage(p,ahead,terrain,vectorBase && camera.scale<100?&displayed:nullptr);reframe=true;
        }
    }
    auto displayKey=cardTimes?ridebook::RunKey{}:trip.displayTrain();auto plan=timetable.plan(displayKey);
    if(timedPath())plan=cardRide->passage.active().plan();
    int call=badge::nextMapCall(plan,loc.s,model.ok?model.next:-1);
    bool changed=redraw || reframe || waiting!=printedWaiting || cardRevision!=printedRide || extra!=twoRows || !ridebook::sameRun(inkTrain,displayKey) || inkTable!=timetable.tag || inkCall!=call;
    bool atPlatform=!waiting && (densityEnabled || model.platform || solution.train.trackCount);
    if(!changed && atPlatform && !chartGesture.moving())changed=labelFrames.touches(badge::markerBox(camera,p.p,10));
    if(changed){
        if(aheadMap::pending && (manual || waiting || !badge::sameTransform(displayed,camera)))aheadMap::forget();
        if(!chartGesture.moving())ui.load(false);
        uint32_t baseStart=micros(),renderStart=millis();++work.bases;
        {
            badge::CardInk ink{base,{faces[0],faces[1],faces[2]}};uint32_t started=millis();
            bool fast=manual && chartGesture.moving();sdTerrain.beginFrame();
            bool useCard=!sdOnly && (manual || (hasFix && awayFromTable && !replay.active()));
            if(useCard && !fast && !testOwns && !lowPower && bench.phase==badge::Bench::Idle){
                relief.openEurope=[](badge::Terrain& dem){return sdTerrain.open(dem);};
                if(((terrain || manual || camera.scale<=85) && !sdTerrain.known) || (sdTerrain.detailed && camera.scale<=85))sdTerrain.open(relief);
            }
            auto tracks=[](badge::CardInk& c,const badge::Page& p)->unsigned{
                return relief.openEurope && sdTerrain.open(relief)?sdTerrain.paintRails(c,p):0;};
            auto scenery=[](const badge::Page& p)->badge::CardScenery*{return relief.openEurope && sdTerrain.open(relief)?sdTerrain.scenery(p):nullptr;};
            auto labels=mapStops(plan,call);labelFrames.n=0;labels.protect=&labelFrames;
            if(atPlatform)labels.marker=badge::markerBox(camera,p.p);
            if(view==View::Endurance)labels.header=badge::eco::Header;
            auto stats=sdOnly?sdTerrain.draw(relief,ink,camera,manual,labels,fast || lowPower || testOwns):
                badge::drawSwiss(swiss,ink,camera,manual,fast,&relief,&lakes,&closeShade,labels,tracks,scenery);
            sdTerrain.finish(relief);printedWaiting=waiting;printedRide=cardRevision;inkTrain=displayKey;inkTable=timetable.tag;inkCall=call;
            if(fast){
                int rows=badge::MapRows-(extra?badge::TripRows:0);
                // The panel task owns core 0 during a waveform. Queue background
                // work there only if the previous update has finished.
                if(sdOnly)sdTerrain.preview(scrollSheet,ink,camera,rows,screen.isIdle());
                else scrollSheet.translate(base,camera,rows);
            }else scrollSheet.forget();
            if(!manual || !chartGesture.moving())
                Serial.printf("MAP mode=%s scale=%.2f edges=%u labels=%u summits=%u water=%u contours=%u dem_tiles=%u draw_ms=%lu\n",manual?"browse":"follow",camera.scale,stats.lines,stats.names,stats.summits,stats.water,stats.contours,stats.tiles,(unsigned long)(millis()-started));
            displayed=camera;vectorAt=renderStart;manualDirty=false;if(!manual || !vectorBase)vectorTarget=10000+(vectorTarget+1)%10000;
        }
        work.drawMs+=millis()-renderStart;vectorBase=true;
        twoRows=extra;if(twoRows)badge::reserveTripStrip(base);paintedTrip[0]=paintedClock[0]=paintedHeight[0]=0;
        if(replay.active())book.flag(base,saved::tape?saved::flag():"GPS replay");else if(lowPower)book.flag(base,"GPS paused");else if(waiting && view!=View::Endurance)book.flag(base,hasFix?"Finding railway":"Finding GPS");
        current=0;redraw=false;
        if(!chartGesture.moving())Serial.printf("ATLAS map mode=%s scale=%.2f frames=%lu\n",replay.active()?"replay":waiting?"search":"gps",
            displayed.scale,(unsigned long)screen.framesCompleted());
        cadence.span(cadence.sheet,baseStart);
        // A slow redraw can leave the marker seconds behind its clock.
        // Query the law again for both layers before publishing the page.
        uint32_t painted=millis();
        if(!waiting && !manual && painted-now>=40){
            ++cadence.stale;now=painted;solution=sample(now);waiting=!solution.visible();
            p=solution.pose;
            if(waiting)redraw=true;
        }
    }
    if(ecoActive)ecoPaintAt=snapshot;
    markerLayer(now,solution,changed || ecoActive,manual);
    if(!changed && !manual && !waiting && view!=View::Endurance && !saved::tape)aheadMap::consider(now,p);
}
void markerLayer(uint32_t now,const MapEstimate& solution,bool changed,bool manual){
    auto& p=solution.pose;auto& loc=solution.loc;auto& model=solution.train.point;
    auto modelNow=rideNow(now);
    bool waiting=!solution.visible(),regional=regions.active()>=0,gap=modelNow-lastFix>3000;
    // The marker restores the most recent probability layer, even between density updates.
    // Keep the cartography intact for browsing and for the next update.
    int rows=badge::MapRows-(twoRows?badge::TripRows:0);
    bool band=densityEnabled && !waiting;
    static int bandX=-1,bandY=-1;static uint32_t bandFix=0,bandRevision=0;
    auto xy=displayed.pixel(p.p);int px=lroundf(xy.x),py=lroundf(xy.y);
    uint32_t revision=timedPath()?cardRide->passage.revision():trip.revision;
    bool refreshBand=band && (changed || px!=bandX || py!=bandY || bandFix!=lastFix ||
            bandRevision!=revision || now-densityAt>=(p.v>0?300u:1000u));
    if(changed || refreshBand){
        if(refreshBand){
            densityAt=now;bandX=px;bandY=py;bandFix=lastFix;bandRevision=revision;
            int line=regions.active();auto& law=*solution.density();
            uint32_t started=micros();
            unsigned drawn=badge::drawRibbon(frame,base,displayed,labelFrames,manual,rows,
                law,lineLength(line),[&](float s){return linePose(line,s,1,0,field::Coasting);},&solution.axes);
            cadence.span(cadence.ribbon,started);
            if(changed && !chartGesture.moving())Serial.printf("BELIEF map paths=%u strokes=%u source=%s\n",law.n,drawn,solution.source);
        }
        marker=new(markerMem) field::Marker(refreshBand?frame:base,frame,rows,540);
        prevStatus[0]=paintedTrip[0]=paintedClock[0]=paintedHeight[0]=0;
    }
    resumeCamera=false;
    auto page=displayed;auto uv=page.pixel(p.p);auto v=page.panelDir(p.d);
    bool outside=uv.x<0 || uv.x>=540 || uv.y<0 || uv.y>=badge::MapRows-(twoRows?badge::TripRows:0);
    bool hide=outside || lowPower || waiting;
    int heading=p.v>.8f && p.state!=field::Free?field::headingFor(v):-1;
    int mx=hide?-40:int(lroundf(uv.y)),my=hide?-40:539-int(lroundf(uv.x));
    bool moved=marker->move(mx,my,heading,solution.hollow());
    // The speed instrument reports a fresh receiver speed, including at a fork where the marker waits.
    int speed=!lowPower && hasFix?measuredSpeed.kmh(modelNow):-1;
    bool estimated=false;
    if(!lowPower && speed<0){speed=solution.estimatedKmh();estimated=speed>=0;}
    char text[37];h752::footer(text,speed,battery.soc,batteryTime,false,estimated);
    bool status=strcmp(text,prevStatus)!=0;if(status){book.status(frame,text,twoRows);strcpy(prevStatus,text);}
    char height[8]={};
    if((hasFix || solution.scheduleOnly) && !lowPower){
        float h=NAN;
        if(timedPath() && solution.axes.graph==&cardRide->passage && solution.train.point.ok)
            h=cardRide->passage.height(solution.loc.s);
        else if(!solution.axes.trace && regional && loc.s>=0 && (!gap?loc.lateral2<=50*50:
            (model.ok && now-anchor.at<=1800000) || (motion.line==regions.active() && now-motion.at<=120000)))
            h=railHeight.at(regions.active(),loc.s);
        nmea.height.format(height,modelNow,h);
    }
    bool heightChanged=strcmp(height,paintedHeight)!=0;
    if(heightChanged){book.height(frame,height,twoRows);strcpy(paintedHeight,height);}
    bool clockChanged=strcmp(clockLine,paintedClock)!=0;
    if(clockChanged){book.clock(frame,view==View::Endurance?"":clockLine,twoRows);strcpy(paintedClock,clockLine);}
    if(view==View::Endurance && (changed || clockChanged || refreshBand)){
        badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};
        badge::eco::Snapshot shot{gpsClock,rideUtc(now),zone.display(),zones,
            ecoActive?badge::eco::left(ecoPolicy.ink.interval,now-ecoPaintAt):0};
        shot.header(ink,ecoActive,h752::supply(battery)==h752::Supply::Usb,
                    saved::tape?saved::flag():replay.active()?"Walensee replay":nullptr);
        if(ecoActive && !hide && timedPath() && !cardRide->passage.diverted() && !cardRide->passage.incomplete()
                && cardRide->passage.branches()==1 && solution.axes.graph==&cardRide->passage)
            shot.trail(ink,displayed,labelFrames,rows,p.p,[&](uint32_t ms,field::Pose& f){
                return cardRide->passage.ahead(f,now,ms);
            });
    }
    bool serviceChanged=twoRows && strcmp(tripLine,paintedTrip)!=0;
    if(serviceChanged){badge::clearTripStrip(frame);badge::CardInk ink{frame,{faces[0],faces[1],faces[2]}};
        badge::paintTripLine(ink,tripLine);strcpy(paintedTrip,tripLine);}
    if(changed || refreshBand || moved || status || clockChanged || heightChanged || serviceChanged){
        uint32_t submit=micros();present(now);cadence.span(cadence.submit,submit);
        if(!retryPage){++cadence.publishes;cadence.markerMoves+=moved;}
    }
    cadence.end=micros();
}
// The timetable lends time back to the application between page reads.
// Keep ownership of SPI and the journey here. Drain bytes now, then deliver
// the fixes in the main loop after the search has committed or rolled back.
bool serviceReceiver(){
    if(!replay.active() && Serial1.available())drainReceiver(millis());
    return true;
}
bool serviceTimetable(){
    serviceReceiver();
    using J=eur::CardJourney;
    auto phase=cardRide?cardRide->phase:J::Idle;
    bool input=ui.occupied() || digitalRead(0)==LOW;
    if(input)return phase!=J::Scanning;
    // A strict expansion keeps the old clocks queryable. Freeze only
    // while their storage is being reused for unrelated services.
    if(phase==J::Replacing && !cardRide->passage.ready())return true;
    auto now=millis();
    if(now-lastTick<40 || !marker || !vectorBase || splash ||
       (view!=View::Rail && view!=View::Terrain && view!=View::Overview) ||
       ecoActive || redraw || retryPage || manualClear || refreshDue || touchMap || detached)return true;
    lastTick=now;cadence.begin();
    auto start=micros();auto live=positionAt(now);cadence.span(cadence.model,start);
    if(live.visible() && badge::followMargin(displayed.pixel(live.pose.p))>=0)
        markerLayer(now,live,false,false);
    else cadence.end=micros();
    return true;
}
#include "endurance_device.inc"
#include "phone_device.inc"
#if defined(H752_ATLAS_PROFILE) && defined(H752_ACQUIRE_BENCH)
#include "acquisition_bench.inc"
#endif
#ifdef H752_GNSS_LAB
#include "flash_skyline_device.inc"
#endif
}
void setup(){
    Serial.begin(115200);bootId=esp_random();powerReport();
    auto zoneData=(uint8_t*)ps_malloc(badge::WorldZones::Scratch);
    if(!zones.begin(zoneStart,size_t(zoneEnd-zoneStart),zoneData,[](uint8_t* dst,size_t n,const uint8_t* src,size_t len){
            return tinfl_decompress_mem_to_mem(dst,n,src,len,TINFL_FLAG_PARSE_ZLIB_HEADER)==n;})){
        zones={};free(zoneData);Serial.println("CLOCK zone index unavailable");}
    rtc_gpio_deinit(GPIO_NUM_0);pinMode(0,INPUT_PULLUP);boot.begin(digitalRead(0)==LOW,millis());pinMode(11,OUTPUT);digitalWrite(11,LOW);
    Wire.begin(39,40,100000);Wire.setTimeOut(40);
#ifdef H752_ATLAS_PROFILE
    usbTest::recover();
#endif
    rtc::restore();assist::restore();
    powerCheck();if(battery.valid())h752::updateReg(h752::Charger,2,0x40,0x40);
    if(!battery.valid() || battery.battery<0 || h752::readReg(h752::Expander,0)<0 || !psramFound()){Serial.println("ATLAS Pro hardware check failed");return;}
    if(auto memory=ps_malloc(sizeof(badge::SkyLog)))skyLog=new(memory) badge::SkyLog{};
    if(auto memory=ps_malloc(sizeof(Trace)))trace=new(memory) Trace{};
    gpsPower(!lowPower);Serial1.setRxBufferSize(4096);Serial1.begin(baud,SERIAL_8N1,44,43);
#ifdef H752_GNSS_LAB
    startReceiverLab();
#endif
    bootRadioStage("uart-open");
    if(!(sdOnly?book.beginUI():book.begin()) || !(base=(uint8_t*)ps_malloc(field::Plane)) || !(frame=(uint8_t*)ps_malloc(field::Plane))){Serial.println("ATLAS portrait allocation/pack failure");return;}
#ifdef H752_EUROPE
    badge::card::quickAtlas={quickStart,size_t(quickEnd-quickStart)};
    if(!allocateJourney()){Serial.println("SD journey allocation failed");return;}
    replay.open(traceStart,traceEnd-traceStart);
    Serial.printf("MAP SD only, replay=%d psram_free=%u\n",replay.available(),ESP.getFreePsram());
#else
    annual=book.annualTimetable();
    if(timetable.load(annual.p,annual.len))Serial.printf("RIDE full edition through UTC %u; offline weekday profiles ready\n",timetable.until-1);
    else{auto table=book.diagnostic("SCHD");if(!timetable.load(table.p,table.len))Serial.println("RIDE timetable unavailable");}
    if(!swiss.begin(swissStart,size_t(swissEnd-swissStart))){Serial.println("MAP rail pack unavailable");return;}
    else Serial.printf("MAP CH ready nodes=%u edges=%u relief_m=%u psram_free=%u\n",swiss.nodeCount(),swiss.edgeCount(),swiss.cellSize(),ESP.getFreePsram());
    if(swiss.ready())Serial.printf("MAP scenic ready=%d\n",int(swiss.beginScenery(scenicStart,size_t(scenicEnd-scenicStart))));
#ifndef H752_BATTERY_FIXTURE
    relief.core.open({terrainStart,size_t(terrainEnd-terrainStart),nullptr});
#endif
    auto fs=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,ESP_PARTITION_SUBTYPE_DATA_SPIFFS,"spiffs");
    if(fs)relief.detail.open({fs,fs->size,[](const void* part,size_t off,void* out,size_t len){
        return esp_partition_read(static_cast<const esp_partition_t*>(part),off,out,len)==ESP_OK;}});
    lakes.open(lakeStart,size_t(lakeEnd-lakeStart));
    auto traceData=book.replayTrace();replay.open(traceData.p,traceData.len);
    closeShade.open(closeStart,size_t(closeEnd-closeStart));
    Serial.printf("MAP terrain base_tiles=%u detail_tiles=%u close_tiles=%u lake_rings=%u replay=%d sea_strips=%u\n",relief.core.count(),relief.detail.count(),closeShade.tiles(),lakes.count,replay.available(),lakes.seaStrips);
    auto stationData=book.stationPlaces();if(places.begin(stationData.p,stationData.len))Serial.printf("DWELL station points=%u\n",places.points());
    else Serial.println("DWELL index unavailable; using active line");
    if(regions.begin(travelStart,size_t(travelEnd-travelStart))){
        Serial.printf("RIDE field routes=%u psram_free=%u\n",regions.count(),ESP.getFreePsram());
        timetable.otherName=otherStation;
        auto bookCrc=ridebook::record_crc(travelStart,travelEnd-travelStart);
        if(regions.loadLimits(speedsStart,speedsEnd-speedsStart,bookCrc,book.diagnostic("PATH"))){
            timetable.limits=regions.limits(-1);
            Serial.printf("RIDE speed limits lines=%u psram_free=%u\n",regions.count()+1,ESP.getFreePsram());
        }else Serial.println("RIDE line speeds unavailable");
        if(regions.loadTracks(tracksStart,tracksEnd-tracksStart,bookCrc,book.diagnostic("PATH"))){
            timetable.tracks=regions.tracks(-1);Serial.println("RIDE platform tracks ready");
        }else Serial.println("RIDE platform tracks unavailable");
        if(!portals.open(portalStart,portalEnd-portalStart,bookCrc,ridebook::record_crc(swissStart,swissEnd-swissStart),regions.count()))
            Serial.println("RIDE tunnel index unavailable");
        if(!railHeight.open(heightsStart,heightsEnd-heightsStart,bookCrc,regions.count()))
            Serial.println("RIDE rail elevation unavailable");
    }else Serial.println("RIDE field pack unavailable; using pilot");
#endif
    const char* basic[]={"FONT","F024","F032"};const char* extra[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;++i){auto f=book.diagnostic(basic[i]),x=book.diagnostic(extra[i]);size_t h=16+i*8,glyph=h*h/16;
        if(f.len!=95*glyph || x.len!=8*glyph){Serial.println("ATLAS menu font size failed");return;}faces[i]={f.p,x.p};}
    if(!sdOnly)badge::checkFonts(book,base,frame);
    bootRadioStage("before-touch-light");
    densityEnabled=badge::preference("band",1)!=0;
    Serial.printf("BELIEF band=%u restored\n",unsigned(densityEnabled));
    touch.begin();light.restore(badge::readLight());analogWrite(11,light.duty());
    Serial.printf("LIGHT restored level=%u duty=%u\n",light.level,light.duty());
    screen._config.i2c.wire=&Wire;screen.setAutoShutdown(false);screen.setIdleTimeout(5);
    bootRadioStage("before-panel");if(!screen.begin()){Serial.println("ATLAS display init failed");return;}
    screen.clear();refresh.reset(millis());bootRadioStage("after-clear");
    if(!ui.begin()){Serial.println("ATLAS input allocation failed");return;}
    ui.load(false);
#ifndef H752_EUROPE
    loadTrial();
#endif
    bool armed=flight.resume();
    if(sdOnly)rideCard.verified=saved::verified;
    rideMedia.start(bootId,(badge::FlightRow*)ps_malloc(decltype(rideMedia)::Slots*sizeof(badge::FlightRow)),armed);
    if(sdOnly && armed)startRouteAudit();
    assist::loadCache();
    if(armed)flightEvent(millis(),3);if(h752::supply(battery)==h752::Supply::Usb)storageReport();ready=true;baudAt=millis();Serial.println("ATLAS portrait ready; live GPS default");
}
void loop(){uint32_t now=millis();
#ifdef H752_ATLAS_PROFILE
    usbTest::tick(now);
#endif
    if(ready){input(now);now=millis();}
    // A BOOT timer may have returned solely to save the trip. Check power
    // before scheduling a new basemap or receiver search.
    if(now-lastPower>=((view==View::Power || view==View::UsbDrive)?1000u:5000u)){
        lastPower=now;powerCheck();
        if(ready && reserveTick(millis()))return;
        if(!testOwns){rtc::update(millis());gnssReport(now);if(sleepCount)powerReport();}
#ifdef H752_ATLAS_PROFILE
        usbTest::ecoRun.poll(millis()-now);
#endif
    }
    if(ready){
        if(retryPage && !ecoActive && !ui.occupied()){redraw=true;cardVisible=false;retryPage=false;}
        if(redraw && !ecoActive && !testOwns && !ui.waiting()){lastTick=millis();show(lastTick);}now=millis();
        // A replay seek can have thousands of epochs ready. Preserve the
        // receiver → meter → atlas ordering, yielding between short slices.
        const uint32_t slice=now;
        bool cardSafe;
        for(unsigned pass=0;;++pass){
#ifndef H752_EUROPE
            if(testOwns){trialUart(now);trialStep(now);}
            else
#endif
            {gps(now);auto tick=rideNow(now);rideEpochs.drain(tick,recordRide);trip.idle(rideEpochs.observedThrough(tick));
                if(!sdOnly){throughTick(now);if(!ui.waiting())junctionVote(now);}}
            now=millis();cardSafe=!testOwns && rail && !lowPower && !tripped && !replay.active() && bench.phase==badge::Bench::Idle && !receiverBusy() && !ui.waiting();
            if(cardSafe){flightVerifyTick();cardWork(now);}
            else if(sdOnly && replay.active() && !testOwns && !lowPower && !tripped && !ui.waiting())cardWork(rideNow(now),bool(saved::tape));
            if(!saved::tape || !saved::tape->clock.catchingUp() || saved::tape->empty() ||
               pass>=31 || testOwns || lowPower || tripped || touchMap || ui.occupied())break;
            now=millis();if(now-slice>=8)break;
        }
        if(view==View::Trains && cardPicker && cardRide->changingPage() && now-cardPageAt>5000){
            cardRide->cancelPage();redraw=true;
        }
        now=millis();flightCardTick(now,cardSafe && !ui.waiting());
        if(!sdChecked && now>=25000)checkCard(now);
#ifdef H752_CODEC_PROBE
        codec.tick(now,h752::supply(battery)==h752::Supply::Usb,!testOwns && !lowPower && !ui.waiting() && !replay.active() && bench.phase==badge::Bench::Idle);
#endif
#ifdef H752_GNSS_LAB
        shadowTick(millis());
#endif
#ifndef H752_EUROPE
        if(testNapNext && view==View::BatteryTest){testNapNext=false;sleepNow(false,true);return;}
        if(restLater && view==View::BatteryTest && now-restAt>=60000){
            restLater=false;if(h752::supply(h752::sample())!=h752::Supply::Usb){sleepNow(false,false,true);return;}}
#endif
        assist::tick(millis());
        if(enduranceCycle(millis())){delay(1);return;}
#ifdef H752_MOTION_BUILD
        motionBuild::tick(cardSafe);
#endif
        now=millis(); // Card and radio work can take more than one frame.
        if(now-lastTick>=(manualDirty?32u:40u) && !ui.waiting()){lastTick=now;show(now);
            if((refreshDue || manualClear) && !testOwns && ui.clearIdle())clearComplete();}
    }delay(1);}
#endif
