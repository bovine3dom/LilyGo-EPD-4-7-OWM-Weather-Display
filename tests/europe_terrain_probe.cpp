// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/card_tracks.h"
#include "../firmware/atlas_pro/src/card_edition.h"
#include "portrait_preview.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <openssl/sha.h>
#include <vector>
using namespace badge;
struct Input {
    std::ifstream f;size_t n;unsigned reads=0,bytes=0;
    explicit Input(const char* path):f(path,std::ios::binary),n(std::filesystem::file_size(path)){}
    static bool get(const void* ptr,size_t at,void* out,size_t n){auto& self=*(Input*)ptr;
        ++self.reads;self.bytes+=n;return bool(self.f.seekg(at).read((char*)out,n));}
};
static bool sha(const char* p,size_t n,const char* hex){unsigned char b[32];SHA256((const uint8_t*)p,n,b);const char d[]="0123456789abcdef";
    for(int i=0;i<32;++i)if(hex[2*i]!=d[b[i]>>4] || hex[2*i+1]!=d[b[i]&15])return false;
    return true;}
int main(int argc,char** argv){
    if(argc<3)return 1;
    std::string op=argv[1];Input src(argv[2]);
    if(op=="edition"){std::string text{std::istreambuf_iterator<char>(src.f),{}};card::TerrainRef r;
        if(!card::terrainRef(text.data(),text.size(),sha,r))return 2;
        std::cout<<r.gen<<' '<<r.bytes<<' '<<r.hash<<'\n';return 0;}
    Terrain dem;MapBytes bytes{&src,src.n,Input::get};if(!dem.europe.open(bytes))return 2;
    if(op=="priority" && argc==5){Input core(argv[3]),detail(argv[4]);MapBytes a{&core,core.n,Input::get},b{&detail,detail.n,Input::get};
        if(!dem.core.open(a) || !dem.detail.open(b))return 2;
        ElevGrid reference;unsigned fine=0,base=0;
        for(int x=-26;x<=18;++x)for(int y=-37;y<=13;++y){bool f=dem.detail.load(x,y,reference);if(!f && !dem.core.load(x,y,reference))continue;
            if(!dem.load(x,y) || dem.grid.cell!=reference.cell || memcmp(reference.z.get(),dem.grid.z.get(),2*(reference.n+1)*(reference.n+1)))return 3;
            if(f)++fine;else ++base;}
        if(!fine || !base || src.reads!=1)return 4;
        std::cout<<"{\"preferred_detail_tiles\":"<<fine<<",\"preferred_base_tiles\":"<<base<<",\"continent_payload_reads\":0}\n";return 0;}
    if(op=="samples"){int x,y,i,j;while(std::cin>>x>>y>>i>>j){
        if(!dem.load(x,y) || i<0 || j<0 || i>dem.grid.n || j>dem.grid.n || dem.grid.height(i,j)==INT16_MIN)std::cout<<"void\n";
        else std::cout<<4*dem.grid.height(i,j)<<'\n';}
        return 0;}
    if((op!="render" && op!="track") || argc<9 || argc>11)return 1;
    Page p{std::stoi(argv[3]),std::stoi(argv[4]),std::stof(argv[5]),0,1,0,0,0,0};
    float a=std::stof(argv[6])*.01745329252f;p.ux=sinf(a);p.uy=cosf(a);
    std::vector<uint8_t> fb(field::Plane);CardInk card{fb.data(),{}};SheetInk ink{card};unsigned tiles=0;
    float rx=p.scale*(270*std::abs(p.uy)+MapRows*.5f*std::abs(p.ux)),ry=p.scale*(270*std::abs(p.ux)+MapRows*.5f*std::abs(p.uy));
    auto contours=op=="render"?drawGround(dem,ink,p,rx,ry,tiles):0;unsigned black=0,records=0,railPages=0;int level=-1;
    if(argc>=10){Input track(argv[9]);CardTracks rails;int fail=argc==11?std::stoi(argv[10]):-1;
        auto rd=[&](uint32_t pg,uint8_t* out){return int(track.reads)!=fail && pg<track.n/4096 && Input::get(&track,pg*4096,out,4096);};
        records=rails.draw(card,p,track.n,rd);railPages=rails.pages;level=rails.level;}
    for(auto byte:fb)black+=__builtin_popcount(byte);
    preview::save(fb.data(),argv[7],argv[8]);
    std::cout<<"{\"tiles\":"<<tiles<<",\"contour_segments\":"<<contours<<",\"black_pixels\":"<<black<<",\"file_reads\":"<<src.reads<<",\"read_bytes\":"<<src.bytes<<",\"track_records\":"<<records<<",\"track_pages\":"<<railPages<<",\"track_level\":"<<level<<"}\n";
    return 0;
}
