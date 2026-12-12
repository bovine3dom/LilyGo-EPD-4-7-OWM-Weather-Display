// SPDX-License-Identifier: GPL-3.0-only
// Compare all expanded pilot graph references against the original uncompressed FATL book.
#include "../firmware/atlas_pro/src/book.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

using namespace badge;
static Part section(const std::vector<uint8_t>& raw,const char* tag){
    assert(raw.size()>=8 && !memcmp(raw.data(),"FATL\1\0",6));
    for(unsigned i=0;i<val<uint16_t>(raw.data()+6);++i){
        assert(8+16*(i+1)<=raw.size());auto e=raw.data()+8+16*i;
        if(memcmp(e,tag,4))continue;
        size_t off=val<uint32_t>(e+4),size=val<uint32_t>(e+8);
        assert(off+size<=raw.size());return {raw.data()+off,size};
    }
    assert(false);return {};
}
int main(int argc,char** argv){
    assert(argc==3);std::ifstream f(argv[1],std::ios::binary);assert(f);
    std::vector<uint8_t> b{std::istreambuf_iterator<char>(f),{}};
    auto v=section(b,"VERT"),e=section(b,"EDGE"),bins=section(b,"BINS"),refs=section(b,"EIDS");
    Book map;assert(map.begin());
    auto year=map.annualTimetable();
    std::ifstream annual(argv[2],std::ios::binary);assert(annual);
    std::vector<uint8_t> expected{std::istreambuf_iterator<char>(annual),{}};
    assert(year.p && year.len==expected.size() && !memcmp(year.p,expected.data(),year.len));
    size_t n=v.len/8,m=e.len/9,visited=0;
    assert(n>0 && m>32768 && n<=65536 && m<=65536 && m*2>65535);
    std::vector<std::vector<unsigned>> adjacency(n);
    for(unsigned i=0;i<m;++i){
        auto p=e.p+9*i;auto x=map.edge(i);
        assert(unsigned(x.a)==val<uint32_t>(p) && unsigned(x.b)==val<uint32_t>(p+4) && x.flags==p[8]);
        adjacency.at(x.a).push_back(i);adjacency.at(x.b).push_back(i);
    }
    for(unsigned i=0;i<n;++i){
        auto p=v.p+8*i;auto pos=map.node(i);
        assert(pos.x==val<int32_t>(p) && pos.y==val<int32_t>(p+4));
        size_t j=0;map.incident(i,[&](unsigned k){assert(adjacency[i].at(j++)==k);});
        assert(j==adjacency[i].size());
    }
    for(size_t i=0;i<bins.len;i+=12){
        auto p=bins.p+i;unsigned start=val<uint32_t>(p+4),count=val<uint32_t>(p+8),j=0;
        assert(start+count<=refs.len/4);
        field::V centre{val<int16_t>(p)*512.f+256,val<int16_t>(p+2)*512.f+256};
        map.nearby(centre,0,[&](unsigned k){
            assert(j<count && k==val<uint32_t>(refs.p+4*(start+j)));++j;
        });
        assert(j==count);visited+=j;
    }
    assert(visited==refs.len/4);
    std::cout<<"Pilot index: "<<n<<" vertices, "<<m<<" edges, "<<m*2
             <<" incidences and "<<visited<<" cell references match the source.\n";
}
