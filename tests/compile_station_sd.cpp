// SPDX-License-Identifier: GPL-3.0-only
// Compile with the badge toolchain. The caller owns the buffers and the read-only file.
#include "../tools/ridebook/station_file.hpp"
#include "../tools/ridebook/route_card.hpp"
#include "../tools/ridebook/station_log.hpp"
#include "../tools/ridebook/station_nvs.hpp"
#include "../tools/field_atlas/rail_tiles.hpp"
#include <FS.h>
using namespace ridebook::sd;
using CardFile = fs::File;
static_assert(sizeof(StationCard) + sizeof(StationSearch) + sizeof(StationRide) + sizeof(StationCard::Area) +
                      sizeof(Answer) <
                  64 * 1024,
              "card search RAM budget");
extern "C" {
bool stationOpen(CardFile &f, StationCard &card, const uint8_t (&key)[32]) {
    ReadStationPage<CardFile> rd{f};
    return card.open(rd, f.size(), key);
}
bool stationFix(CardFile &f, StationCard &card, StationRide &ride, ReceiverEpoch fix,
                StationCard::Area &scratch) {
    ReadStationPage<CardFile> rd{f};
    return ride.measured(
        fix, [&](const Observation &at) { return card.nearby(rd, at, 450, scratch) == Status::Ok; });
}
Status stationCandidates(CardFile &f, StationCard &card, StationSearch &search, StationRide &ride,
                         Answer &candidates) {
    ReadStationPage<CardFile> rd{f};
    return ride.matches(card, search, rd, 450, 300, 900, candidates);
}
bool stationDetail(CardFile &f, StationCard &card, const Match &m, Detail &result) {
    ReadStationPage<CardFile> rd{f};
    return describe(card, rd, m, result);
}
bool stationSuggestion(CardFile &f, StationCard &card, StationRide &ride, Detail &result) {
    ReadStationPage<CardFile> rd{f};
    return ride.suggestion(card, rd, result);
}
StationLog::State stationCheckpoint(nvs_handle_t handle, StationRide &ride, bool save) {
    StationNvs store{handle};
    return save ? StationLog::save(store, ride) : StationLog::load(store, ride);
}
bool routeOpen(CardFile &f, RouteCard &shape, const uint8_t (&edition)[32], const uint8_t (&station)[32]) {
    ReadStationPage<CardFile> rd{f}; return shape.open(rd, f.size(), edition, station);
}
PathStatus routeStart(CardFile &f, RouteCard &shape, const Detail &train, unsigned call, CurveLeg &leg, uint8_t &flags) {
    ReadStationPage<CardFile> rd{f}; return shape.leg(rd, train.run, call, leg, flags);
}
PathStatus routeAt(CardFile &f, RouteCard &shape, CurveLeg &leg, uint32_t cm, CurvePosition &point) {
    ReadStationPage<CardFile> rd{f}; return shape.position(rd, leg, cm, point);
}
FixStatus routeMeasure(CardFile &f, RouteCard &shape, const CurveLeg &leg, CurvePosition fix, uint32_t from,
                       uint32_t to, unsigned radius, LocatedFix &measured){
    ReadStationPage<CardFile> rd{f}; return shape.locateFix(rd, leg, fix, from, to, radius, measured);
}
static_assert(sizeof(RouteCard)+sizeof(CurveLeg)+sizeof(CurvePosition)+sizeof(LocatedFix)<4608,"route cache and cursor budget");
__attribute__((section(".probe"))) extern char const routeWorkingState[sizeof(RouteCard)+sizeof(CurveLeg)+sizeof(CurvePosition)+sizeof(LocatedFix)] = {};
using namespace field::tiles;
bool railTilesOpen(CardFile &f, RailTiles &map, const uint8_t (&source)[32]){
    ReadStationPage<CardFile> rd{f};return map.open(rd, f.size(), source);
}
Result railDetail(CardFile &f,RailTiles &map,Box box,unsigned budget,void (*draw)(const Edge&)){
    ReadStationPage<CardFile> rd{f};return map.detail(rd,box,budget,draw);
}
Result railOverview(CardFile &f,RailTiles &map,Box box,unsigned level,unsigned budget,void (*draw)(Box,const uint8_t*)){
    ReadStationPage<CardFile> rd{f};return map.overview(rd,box,level,budget,draw);
}
Result railViewport(CardFile &f,RailTiles &map,Box box,int &level,void (*draw)(const Edge&),void (*mask)(Box,const uint8_t*)){
    ReadStationPage<CardFile> rd{f};return map.viewport(rd,box,540,960,6000,512,level,draw,mask);
}
static_assert(sizeof(RailTiles)<9*1024,"rail map page cache and directory budget");
__attribute__((section(".probe"))) extern char const mapWorkingState[sizeof(RailTiles)] = {};
// Build tools can inspect these absolute sizes without executing target code.
__attribute__((section(".probe"))) extern char const
    stationCoreBudget[sizeof(StationCard) + sizeof(StationSearch) + sizeof(StationRide)] = {};
__attribute__((section(
    ".probe"))) extern char const stationAdmitScratch[sizeof(StationCard::Area) + sizeof(Answer)] = {};
}
