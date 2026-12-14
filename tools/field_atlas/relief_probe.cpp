// SPDX-License-Identifier: GPL-3.0-only
// Run the firmware pass for a sequence of cameras or generate the 96 m ink levels.
#include "../../firmware/atlas_pro/src/card_terrain.h"
#include <iostream>
#include <vector>

using namespace badge;
static card::TerrainCard atlas;
static Terrain terrain;

static int tones(){
    int x,y;
    while(std::cin>>x>>y){
        atlas.beginFrame();
        if(!atlas.open(terrain) || !terrain.regional ||
           !terrain.regional->load(x,y,terrain.grid) || terrain.grid.n!=128){
            std::cerr<<"Regional heights unavailable at "<<x<<","<<y<<" grid="<<terrain.grid.n<<"\n";
            return 3;
        }
        uint8_t bytes[4096]{};
        for(int j=0;j<128;++j)for(int i=0;i<128;++i)
            bytes[32*j+i/4]|=terrain.grid.tone(i,j)<<(6-2*(i%4));
        atlas.finish(terrain);
        if(!atlas.known || SPI.active || opens)return 4;
        std::cout.write((char*)bytes,sizeof(bytes));
        if(!std::cout)return 5;
    }
    return std::cin.eof()?0:6;
}

int main(int argc,char** argv){
    if(argc!=2 && argc!=3)return 2;
    root=argv[1];
    if(argc==3)return !strcmp(argv[2],"--tones")?tones():2;
    Page p{};
    std::vector<uint8_t> pixels(field::Plane);
    CardInk target{pixels.data(),{}};
    SheetInk ink{target};
    while(std::cin>>p.x>>p.y>>p.scale>>p.ux>>p.uy){
        target.clear();atlas.beginFrame();
        if(!atlas.open(terrain) || !atlas.detailed)return 3;
        float rx=p.scale*(270*std::abs(p.uy)+MapRows*.5f*std::abs(p.ux));
        float ry=p.scale*(270*std::abs(p.ux)+MapRows*.5f*std::abs(p.uy));
        unsigned tiles=0;
        drawGround(terrain,ink,p,rx,ry,tiles);
        atlas.finish(terrain);
        if(!tiles || !atlas.known || SPI.active || opens)return 4;
        std::cout.write((char*)pixels.data(),pixels.size());
        if(!std::cout)return 5;
    }
    return std::cin.eof()?0:6;
}
