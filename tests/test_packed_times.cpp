// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/packed_times.h"
#include <cassert>
#include <fstream>
#include <vector>

using namespace badge;
using namespace badge::card;
static std::vector<uint8_t> data(const char* path){
    std::ifstream input(path,std::ios::binary);assert(input);
    return {std::istreambuf_iterator<char>(input),{}};
}

int main(int argc,char** argv){
    assert(argc==5);
    auto src=data(argv[1]),blob=data(argv[2]);
    RideRefs refs{};
    auto& ref=refs.times[2];
    ref.bytes=src.size();assert(strlen(argv[3])==64);strcpy(ref.hash,argv[3]);
    unsigned raw=0;
    PackedTimes pack;
    auto open=[&](){return MapBytes{blob.data(),blob.size()};};
    uint8_t out[4096];
    for(unsigned i=ref.bytes;i;i-=4096){
        if(!pack.get(refs,ref,i-4096,out,4096,open)){++raw;continue;}
        assert(!memcmp(out,src.data()+i-4096,sizeof(out)));
    }
    assert(raw==strtoul(argv[4],nullptr,10));
    assert(!pack.get(refs,ref,1,out,4096,open) && !pack.get(refs,ref,0,out,512,open));
    assert(!pack.get(refs,ref,ref.bytes,out,4096,open));
    // Page zero uses the original, so the first stored block is page one.
    unsigned first=sd::le32(blob.data()+64)*512;
    assert(pack.get(refs,ref,4096,out,4096,open));
    for(unsigned offset:{0u,12u,44u,64u,first,first+2,first+4,first+11}){
        pack.clear();blob.at(offset)^=128;
        assert(!pack.get(refs,ref,4096,out,4096,open));
        blob.at(offset)^=128;
        assert(!pack.get(refs,ref,4096,out,4096,open));
    }
    pack.clear();blob.resize(first+2);
    assert(!pack.get(refs,ref,4096,out,4096,open));
}
