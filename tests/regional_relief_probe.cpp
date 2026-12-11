// SPDX-License-Identifier: GPL-3.0-only
#include "regional_files.h"
int main(int argc,char** argv){
    if(argc!=4 && argc!=11)return 1;
    Files io{argv[1]};Input catalog(argv[2],io.reads);RegionalRelief fine;Terrain dem;
    if(!fine.open(catalog.bytes(),&io,Files::open,sha,argv[3]))return 2;
    dem.regional=&fine;dem.regionHeight=[](Terrain& d,int x,int y){return d.regional->load(x,y,d.grid);};
    if(argc==11){Page p{std::stoi(argv[4]),std::stoi(argv[5]),std::stof(argv[6]),0,1,0,0,0,0};float rad=std::stof(argv[7])*.01745329252f;p.ux=sinf(rad);p.uy=cosf(rad);
        std::vector<uint8_t> fb(field::Plane);CardInk card{fb.data(),{}};SheetInk ink{card};unsigned tiles=0,black=0;CardTracks rails;
        float rx=p.scale*(270*fabsf(p.uy)+MapRows*.5f*fabsf(p.ux)),ry=p.scale*(270*fabsf(p.ux)+MapRows*.5f*fabsf(p.uy));
        auto seg=drawGround(dem,ink,p,rx,ry,tiles);auto mapReads=io.reads;Input rail(argv[10],io.reads);
        auto rd=[&](uint32_t pg,uint8_t* out){return rail.bytes().get(size_t(pg)*4096,out,4096);};auto lines=rails.draw(card,p,rail.len,rd);
        for(auto b:fb)black+=__builtin_popcount(b);
        preview::save(fb.data(),argv[8],argv[9]);std::cout<<"{\"height_tiles\":"<<tiles<<",\"relief_reads\":"<<mapReads<<",\"segments\":"<<seg<<",\"tracks\":"<<lines<<",\"black_pixels\":"<<black<<"}\n";return 0;}
    char op;int x,y,i,j;while(std::cin>>op){
        if(op=='H'){std::cin>>x>>y>>i>>j;bool ok=dem.load(x,y) && i>=0 && j>=0 && i<=dem.grid.n && j<=dem.grid.n;int z=ok?dem.grid.height(i,j):INT16_MIN;std::cout<<(z==INT16_MIN?-99999:4*z);}
        else if(op=='W'){std::cin>>x>>y>>i>>j;fine.window(x,y,i,j);std::cout<<0;}
        else if(op=='T'){std::cin>>x>>y;std::cout<<fine.tone(x,y);}
        else if(op=='R')std::cout<<io.reads;
        else if(op=='C'){std::cin>>x>>y>>i;uint32_t digest=2166136261u;unsigned count=0;
            bool ok=fine.contours(x,y,i==48,0,0,12288,12288,[&](int a,int b,int c,int d){for(int v:{a,b,c,d})digest=(digest^unsigned(v))*16777619u;++count;});
            std::cout<<ok<<' '<<count<<' '<<digest;}
        else return 1;
        std::cout<<'\n';}
}
