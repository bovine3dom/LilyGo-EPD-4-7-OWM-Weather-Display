// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/packed_times.h"
#include "../firmware/atlas_pro/src/paint_tiles.h"
#include "../firmware/atlas_pro/src/motion_trial.h"
#include "../firmware/atlas_pro/src/motion_hours.h"
#include <cassert>
#include <fstream>
#include <vector>

using namespace badge;
using namespace badge::card;
static std::vector<uint8_t> data(const char* path){
    std::ifstream input(path,std::ios::binary);assert(input);
    return {std::istreambuf_iterator<char>(input),{}};
}

static void coast(){
    // Three neighbours: void in the fine DEM, sea level and an uncompressed land tile.
    std::vector<uint8_t> file(1024+4096,0);
    TerrainRef refs{};refs.regions.bytes=4096;
    memset(refs.regions.hash,'0',64);memset(refs.digest,'1',64);
    auto h=file.data(),idx=h+512,r=idx+12;
    auto put=[](uint8_t* d,uint32_t v){memcpy(d,&v,4);};
    memcpy(h,"IP96",4);h[8]=3;h[10]=1;put(h+12,file.size());put(h+508,mapCrc(h,508));
    memcpy(idx,"IX96",4);put(idx+4,1);memcpy(idx+8,h+508,4);
    put(r,UINT32_MAX);
    put(r+32,123);put(r+36,1024);put(r+40,4096);file[1024]=0xc6;
    put(r+44,sd::crc32(h+1024,4096,2));put(idx+508,mapCrc(idx,508));
    AtlasCache cache;PaintTiles paint;
    unsigned reads=0;
    auto get=[&](int x){
        return paint.get(cache,refs,x,0,[&](){++reads;return MapBytes{h,file.size()};});
    };
    assert(!get(0));
    auto first=reads;assert(!get(0) && !get(-1) && !get(1)[0] && reads==first);
    assert(get(2)[0]==0xc6 && reads==first+1);
    file[1024]^=1;
    assert(!get(0) && get(2)[0]==0xc6 && reads==first+1);
    paint.clear();cache.clear();
    assert(!get(2));
}

static void hours(){
    // Two 255-row event pages and one last row. Exercise every bin,
    // a midnight crossing, and the same bin on the next service day.
    uint8_t bytes[4+40+14]{};
    quickAtlas={bytes,sizeof bytes};
    memcpy(bytes,"QAT1MH01",8);
    ObjectRef ref{};ref.bytes=4*4096;memset(ref.hash,'0',64);
    auto put=[](uint8_t* d,uint32_t v){memcpy(d,&v,4);};
    put(bytes+40,14);
    auto body=bytes+44;
    put(body,511);put(body+4,0x80000001);body[8]=2;
    put(body+10,sd::crc32(body,10));
    for(unsigned i=0;i<32;++i){
        MotionHours m(ref,511);
        m.include(5400*i,0,0,172800);
        assert(m.skip(254)==(i%16!=0) && m.skip(255)==(i%16!=15) && m.skip(510)==(i%16!=1));
    }
    MotionHours midnight(ref,511);
    midnight.include(86399,1,6364,172800);
    assert(!midnight.skip(0) && !midnight.skip(509) && midnight.skip(510));
    midnight.include(5400,0,0,172800);
    assert(!midnight.skip(510));
    MotionHours start(ref,511);
    start.include(-300,300,6364,172800);
    assert(!start.skip(0) && start.skip(255));
    MotionHours finish(ref,511);
    finish.include(86400+6364,300,6364,86400);
    assert(!finish.skip(0) && finish.skip(255));
    auto fallback=[&](unsigned rows){
        MotionHours m(ref,rows);m.include(40000,0,0,172800);
        assert(!m.skip(0) && !m.skip(255));
    };
    fallback(512);
    ref.hash[1]='a';fallback(511);ref.hash[1]='0';
    body[4]^=1;fallback(511);
    quickAtlas={};fallback(511);
}

int main(int argc,char** argv){
    coast();hours();
    assert(argc==5);
    auto src=data(argv[1]),blob=data(argv[2]);
    RideRefs refs{};
    auto& ref=refs.motion[2];
    ref.bytes=src.size();assert(strlen(argv[3])==64);strcpy(ref.hash,argv[3]);
    MotionSample sample;std::vector<uint32_t> pages;
    for(unsigned j=0;j<src.size()/4096;++j)if(j%13 && (j<480 || j>620))pages.push_back(j);
    auto read=[&](uint32_t j,uint8_t* out){memcpy(out,src.data()+j*4096,4096);return true;};
    assert(sample.build(ref,pages.data(),pages.size(),read) && sample.shuffled);
    PackedTimes trial;unsigned hits=0;
    for(unsigned j=0;j<src.size()/4096;++j){
        uint8_t decoded[4096];
        if(!trial.get(refs,ref,j*4096,decoded,4096,[&](bool){return MapBytes{sample.bytes.get(),sample.size};}))continue;
        assert(std::binary_search(pages.begin(),pages.end(),j));
        assert(!memcmp(decoded,src.data()+4096*j,sizeof(decoded)));++hits;
    }
    assert(hits==sample.stored && hits>pages.size()/2 && hits<pages.size());
    // Simulate writing the SD pack in chunks that cross directory groups.
    MotionPack stream;assert(stream.begin(ref));
    std::vector<uint8_t> disk(stream.header+(src.size()/4096)*MotionPack::Block,0xcd);
    for(unsigned i=0;i<src.size()/4096;){
        unsigned n=std::min(57u,unsigned(src.size()/4096-i));
        auto dst=disk.data()+stream.size;unsigned room=MotionPack::Block*n;
        assert(!stream.append(i,n,nullptr,dst,room-1,read));
        assert(stream.append(i,n,nullptr,dst,room,read));
        assert(!stream.append(i,n,nullptr,dst,room,read));
        i+=n;
    }
    assert(stream.finish() && !stream.finish());
    memcpy(disk.data(),stream.index.get(),stream.header);disk.resize(stream.size);
    trial.clear();hits=0;
    for(unsigned j=0;j<src.size()/4096;++j){
        uint8_t decoded[4096];
        if(!trial.get(refs,ref,j*4096,decoded,4096,[&](bool){return MapBytes{disk.data(),disk.size()};}))continue;
        assert(!memcmp(decoded,src.data()+4096*j,sizeof(decoded)));++hits;
    }
    assert(hits==stream.stored && hits>src.size()/4096/2);
    assert(!sample.build(ref,pages.data(),1,[](uint32_t,uint8_t*){return false;}) && !sample.bytes);
    uint32_t bad[]={1,1,2};
    assert(!sample.build(ref,bad,3,read) && !sample.bytes);
    bad[0]=ref.bytes/4096;assert(!sample.build(ref,bad,1,read));
    unsigned raw=0;
    PackedTimes pack;
    auto open=[&](bool moving){assert(moving);return MapBytes{blob.data(),blob.size()};};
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
    // The timetable with the same source number needs its own failure state.
    refs.times[2]=ref;refs.times[2].hash[0]^=1;
    assert(!pack.get(refs,refs.times[2],4096,out,4096,[&](bool moving){assert(!moving);return open(true);}));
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
