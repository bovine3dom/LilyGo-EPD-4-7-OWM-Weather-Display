// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/rail_height.h"
#include "../firmware/atlas_pro/src/field_trips.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
static std::vector<uint8_t> bytes(const char* path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
    assert(argc==3);auto z=bytes(argv[1]),book=bytes(argv[2]);badge::RailHeight h;badge::FieldTrips lines;
    auto tag=ridebook::record_crc(book.data(),book.size());assert(lines.begin(book.data(),book.size()));
    assert(!h.open(z.data(),z.size(),tag^1,lines.count()) && !h.open(z.data(),z.size()-1,tag,lines.count()));
    z.back()^=4;assert(!h.open(z.data(),z.size(),tag,lines.count()));z.back()^=4;
    assert(h.open(z.data(),z.size(),tag,lines.count()));
    int mountain=-1,base=-1,sea=-1;for(unsigned i=0;i<lines.count();++i){
        std::string n(lines.title(i));if(n=="Gotthard mountain")mountain=i;if(n=="Gotthard base")base=i;if(n=="Ponente")sea=i;
    }assert(mountain>=0 && base>=0 && sea>=0);
    auto check=[&](float m,float expected){float v=h.at(mountain,m);assert(std::isfinite(v) && fabsf(v-expected)<3);};
    check(28919,1107);check(28919+7822,1151);check(43925,1142);
    for(auto line:{-1,sea,int(lines.count())})assert(!std::isfinite(h.at(line,15000)));
    assert(!std::isfinite(h.at(base,.5f*lines.length(base))) && !std::isfinite(h.at(mountain,NAN)) && !std::isfinite(h.at(mountain,1e8)));
    std::cout<<"Summit bore: 1107 / 1151 / 1142 m. Unverified base bore, sea route and wrong journey pack give no rail height.\n";
}
