// SPDX-License-Identifier: GPL-3.0-only
// Run through replay_flight.py to check the recorder fingerprint and the embedded maps first.
#include "flight_mask.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
using namespace ridebook::mask;
static std::vector<uint8_t> bytes(const char* path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static void stats(const char* key,std::vector<float>& values){
    std::cout<<",\""<<key<<"\":{\"n\":"<<values.size();
    if(values.empty()){std::cout<<",\"median\":null,\"p95\":null}";return;}
    std::sort(values.begin(),values.end());auto n=values.size();std::cout<<",\"median\":"<<(values[(n-1)/2]+values[n/2])*.5f
        <<",\"p95\":"<<values[(95*n+99)/100-1]<<'}';
}
int main(int argc,char** argv){
    if(argc!=4){std::cerr<<"Usage: flight-mask travel.bin year.bin capture.ride\n";return 2;}
    auto travel=bytes(argv[1]),year=bytes(argv[2]);badge::FieldTrips lines;badge::Book book;std::ifstream in(argv[3],std::ios::binary);
    if(!in || !book.begin() || !lines.begin(travel.data(),travel.size())){std::cerr<<"Map or input unavailable.\n";return 2;}
    Maps maps(lines,book,year.data(),year.size());if(!maps.table(-1)){std::cerr<<"Pilot timetable unavailable.\n";return 2;}
    Replay replay(maps);FlightRow r;
    while(in.read(reinterpret_cast<char*>(&r),sizeof(r))){
        if(r.tag!=0x31474c52 || r.crc!=ridebook::record_crc(reinterpret_cast<uint8_t*>(&r),sizeof(r)-4))replay.bad();
        else replay.row(r);}
    if(in.gcount() || !in.eof()){std::cerr<<"Incomplete capture.\n";return 2;}
    replay.finish();std::cout<<"{\"dated_raw_fixes\":"<<replay.fixes<<",\"damaged_slots\":"<<replay.damaged<<",\"horizons\":[";
    for(unsigned j=0;j<Replay::H.size();++j){auto& s=replay.scores[j];if(j)std::cout<<',';
        std::cout<<"{\"seconds\":"<<Replay::H[j]<<",\"starts\":"<<s.starts<<",\"returns\":"<<s.returns<<",\"missed_target\":"<<s.missing
                 <<",\"boundary\":"<<s.boundary<<",\"end_of_capture\":"<<s.end<<",\"returns_without_model\":"<<s.returns-s.service.size()
                 <<",\"rider_selected\":"<<s.manual<<",\"automatically_confirmed\":"<<s.confirmed;
        stats("hold_raw_all_m",s.rawHold);stats("model_m",s.service);stats("hold_rail_m",s.railHold);
        stats("last_speed_rail_m",s.cruise);stats("model_paired_with_last_speed_m",s.matchedService);
        stats("model_speed_error_mps",s.speed);stats("last_speed_error_mps",s.lastSpeed);std::cout<<'}';}
    std::cout<<"]}\n";
}
