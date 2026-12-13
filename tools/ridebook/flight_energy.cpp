// SPDX-License-Identifier: GPL-3.0-only
// replay_flight.py verifies the recording and all seven assets first.
#include "flight_energy.hpp"
#include "phone_energy.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
using namespace ridebook::mask;
static std::vector<uint8_t> bytes(const char* path){
    std::ifstream f(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(f),{}};
}
static void group(const EnergyGroup& g,bool signals,Meetings meets){
    std::cout<<"{\"starts\":"<<g.starts<<",\"missed\":"<<g.missed<<",\"cut\":"<<g.cut
             <<",\"unsupported\":"<<g.unsupported<<",\"pairs\":[";
    bool first=true;
    for(auto& p:g.pairs){
        if(!first)std::cout<<',';
        first=false;
        std::cout<<"{\"ms\":"<<p.ms<<",\"manual\":"<<p.manual<<",\"reports\":"<<p.reports
                 <<",\"sharp\":"<<p.sharp<<",\"scores\":{";
        for(unsigned i=0;i<std::size(trials);++i){
            if((trials[i].signals && !signals) || trials[i].meetings>meets)continue;
            if(i)std::cout<<',';
            auto& s=p.score[i];
            std::cout<<'"'<<trials[i].name<<"\":["<<s.observed<<','<<s.raw<<','<<s.spread<<','<<s.predictiveSpread<<']';
        }
        std::cout<<"}}";
    }
    std::cout<<"]}";
}
int main(int argc,char** argv){
    if(argc<2){std::cerr<<"Run replay_flight.py --energy.\n";return 2;}
    auto travel=bytes("travel.bin"),year=bytes("year.bin"),swiss=bytes("swiss.bin");
    auto speeds=bytes("speeds.bin"),tracks=bytes("tracks.bin"),portal=bytes("portals.bin");
    badge::FieldTrips lines;badge::Book book;ridebook::RailPortals portals;
    auto crc=ridebook::record_crc(travel.data(),travel.size());
    if(!book.begin() || !lines.begin(travel.data(),travel.size()) ||
       !lines.loadLimits(speeds.data(),speeds.size(),crc,book.diagnostic("PATH")) ||
       !lines.loadTracks(tracks.data(),tracks.size(),crc,book.diagnostic("PATH")) ||
       !portals.open(portal.data(),portal.size(),crc,ridebook::record_crc(swiss.data(),swiss.size()),lines.count())){
        std::cerr<<"Check the map, speed, platform and portal editions.\n";return 2;
    }
    Maps maps(lines,book,year.data(),year.size());
    if(!maps.table(-1)){std::cerr<<"Pilot timetable unavailable.\n";return 2;}
    bool phone=argc==3 && !strcmp(argv[1],"--phone");
    Calibration replay(maps,portals,phone);
    auto sheet=bytes("signals.bin");auto pilot=book.diagnostic("PATH");
    bool signals=std::ifstream("signals.bin").good();
    if(signals && !replay.signals.open(sheet.data(),sheet.size(),crc,ridebook::record_crc(pilot.p,pilot.len),lines.count())){
        std::cerr<<"Check the signal sheet and both route identities.\n";return 2;
    }
    auto loads=bytes("meets.bin");
    bool supplied=std::ifstream("meets.bin").good();
    if(supplied && !replay.meets.open(loads.data(),loads.size(),crc,ridebook::record_crc(swiss.data(),swiss.size()),maps)){
        std::cerr<<"Check the opposing traffic sheet, map and timetable.\n";return 2;
    }
    auto meets=!supplied?Meetings::Off:replay.meets.timed?Meetings::Timed:Meetings::Average;
    if(phone){
        std::ifstream input(argv[2],std::ios::binary);
        return phoneStream(input,std::cin,std::cout,maps,replay,signals,meets)?0:2;
    }
    for(int i=1;i<argc;++i){
        std::ifstream in(argv[i],std::ios::binary);
        if(!in || !replay.read(in)){std::cerr<<"Incomplete capture.\n";return 2;}
    }
    std::cout.precision(9);
    std::cout<<"{\"dated_raw_fixes\":"<<replay.fixes<<",\"bound_anchors\":"<<replay.anchors
             <<",\"damaged_slots\":"<<replay.damaged<<",\"groups\":{\"first_return\":";
    group(replay.gaps,signals,meets);
    std::cout<<",\"provisional_return\":";
    group(replay.guesses,signals,meets);
    for(unsigned j=0;j<Replay::H.size();++j){
        std::cout<<",\"mask_"<<Replay::H[j]<<"s\":";
        group(replay.fixed[j],signals,meets);
    }
    std::cout<<"}}\n";
}
