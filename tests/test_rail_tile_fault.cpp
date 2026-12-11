// SPDX-License-Identifier: GPL-3.0-only
// Remove the card at each physical read of two real map views. Check hot and cold results across pans.
#include "../tools/field_atlas/rail_tiles.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
namespace t=field::tiles;
struct Input{
    std::ifstream f;unsigned count=0,fail=0;
    explicit Input(const char* path):f(path,std::ios::binary){}
    bool operator()(uint32_t pg,uint8_t* b){if(++count==fail)return false;f.clear();return bool(f.seekg(uint64_t(pg)*4096).read(reinterpret_cast<char*>(b),4096));}
};
struct Frame{
    uint64_t hash=14695981039346656037ull;unsigned items=0;
    void put(uint64_t x){hash=(hash^x)*1099511628211ull;}
    void line(const t::Edge& e){++items;put(e.a.id);put(e.b.id);put(e.a.x);put(e.a.y);put(e.b.x);put(e.b.y);put(e.flags);}
    void mask(t::Box b,const uint8_t* data){++items;put(b.w);put(b.s);put(b.e);for(unsigned j=0;j<128;++j)put(data[j]);}
};
struct View{t::Box box;bool overview;unsigned limit;};
static t::Result draw(t::RailTiles& map,Input& rd,const View& v,Frame& frame){
    if(v.overview)return map.overview(rd,v.box,1,v.limit,[&](t::Box b,const uint8_t* p){frame.mask(b,p);});
    return map.detail(rd,v.box,v.limit,[&](const t::Edge& e){frame.line(e);});
}
int main(int argc,char** argv){
    if(argc!=3)return 2;
    uint8_t key[32];std::string hash=argv[2];if(hash.size()!=64)return 2;
    for(int i=0;i<32;++i)key[i]=std::stoul(hash.substr(2*i,2),nullptr,16);
    auto bytes=std::filesystem::file_size(argv[1]);const View views[]={
        {{-652500,5397500,-630000,5421400},false,80000},{{-1100000,4950000,210000,6110000},true,512},
        {{-15800,5152100,-10900,5155900},false,20000},{{-1080000,5880000,-1070000,5890000},false,4000}};
    t::RailTiles hot;Input warm(argv[1]);assert(hot.open(warm,bytes,key));unsigned failures=0,repeatReads=0;
    for(unsigned j=0;j<8;++j){
        auto v=views[j%4];t::RailTiles cold;Input rd(argv[1]);assert(cold.open(rd,bytes,key));Frame a,b;
        assert(draw(cold,rd,v,a)==t::Result::Ok);assert(draw(hot,warm,v,b)==t::Result::Ok);assert(a.hash==b.hash&&a.items==b.items);
        if(j>=4)continue;
        if(j<3)assert(a.items);
        if(j==3)assert(!a.items);
        for(unsigned n=1;n<=rd.count;++n){
            t::RailTiles m;Input interrupted(argv[1]);interrupted.fail=n;
            Frame pending;bool good=m.open(interrupted,bytes,key)&&draw(m,interrupted,v,pending)==t::Result::Ok;
            assert(!good);++failures; // The UI can keep its old framebuffer when this operation fails.
            m.remove();Frame invalid;assert(draw(m,interrupted,v,invalid)==t::Result::Invalid&&!invalid.items);
            interrupted.fail=0;assert(m.open(interrupted,bytes,key));Frame after;
            assert(draw(m,interrupted,v,after)==t::Result::Ok&&after.hash==a.hash&&after.items==a.items);
        }
        auto before=warm.count;Frame same;assert(draw(hot,warm,v,same)==t::Result::Ok);repeatReads+=warm.count-before;
        assert(same.hash==a.hash&&same.items==a.items);
    }
    std::cout<<"{\"injected_failed_reads\":"<<failures<<",\"hot_cold_comparisons\":8,\"repeat_reads_across_four_views\":"<<repeatReads<<"}\n";
}
