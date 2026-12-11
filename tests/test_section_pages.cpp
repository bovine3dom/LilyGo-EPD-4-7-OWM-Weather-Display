// SPDX-License-Identifier: GPL-3.0-only
// Arguments: file, manifest sha256, vehicle, from-section, calendar, stop, to-section, arr, dep.
#include "../tools/ridebook/section_pages.hpp"
#include <fstream>
#include <vector>
#include <iterator>
#include <string>
#include <iostream>
#include <cassert>
using Reader=ridebook::SectionPages;
int main(int argc,char** argv){
    assert(argc==10);std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> v{std::istreambuf_iterator<char>(f),{}};
    uint8_t ed[32]{};auto hex=std::string(argv[2]);assert(hex.size()==64);
    for(unsigned i=0;i<32;++i)ed[i]=std::stoul(hex.substr(2*i,2),nullptr,16);
    unsigned vehicle=std::stoul(argv[3]),from=std::stoul(argv[4]),service=std::stoul(argv[5]),station=std::stoul(argv[6]);
    int reads=0;uint32_t fault=0;auto read=[&](uint32_t page,uint8_t* b){
        ++reads;uint64_t off=uint64_t(page)*Reader::Size;if(off+Reader::Size>v.size())return false;
        std::memcpy(b,v.data()+off,Reader::Size);if(fault==page+1)b[79]^=1;return true;};
    Reader r;Reader::Link out{};
    ed[0]^=1;assert(!r.open(read,v.size(),ed));ed[0]^=1;assert(!r.open(read,v.size()-1,ed));
    fault=1;assert(!r.open(read,v.size(),ed));fault=0;reads=0;assert(r.open(read,v.size(),ed));
    assert(r.lookup(read,vehicle,from,service,station,out)==Reader::Found);
    assert(out.to==std::stoul(argv[7]) && out.arr==std::stoul(argv[8]) && out.dep==std::stoul(argv[9]));
    std::cout<<r.count<<" verified links; lookup "<<out.vehicle<<"_"<<out.from<<" -> "<<out.vehicle<<"_"<<out.to
        <<" at stop "<<out.stop<<", "<<out.arr<<" -> "<<out.dep<<" service seconds; "<<reads<<" cold 4 KiB reads. Scratch "<<sizeof(r)<<" B.\n";
    assert(r.lookup(read,vehicle,from,service+1,station,out)==Reader::Missing);
    assert(r.lookup(read,vehicle,from,service,station+1,out)==Reader::Missing);
    assert(r.lookup(read,UINT32_MAX,65535,service,station,out)==Reader::Missing);
    assert(r.open(read,v.size(),ed));fault=2+(r.pages/2);assert(r.lookup(read,vehicle,from,service,station,out)==Reader::Invalid);
}
