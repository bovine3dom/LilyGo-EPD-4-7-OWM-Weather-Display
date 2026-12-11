// SPDX-License-Identifier: GPL-3.0-only
#include "regional_files.h"
using namespace badge;
static std::vector<uint8_t> blob(fs::path p){std::ifstream f(p,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
    if(argc!=9)return 1; // mount root, catalogue, digest, card track, flash assets, fine flash tile file, baseline card DEM, output directory
    Files io{argv[1]};Input catalog(argv[2],io.reads),tracks(argv[4],io.reads),base(argv[7],io.reads);RegionalRelief fine;
    if(!fine.open(catalog.bytes(),&io,Files::open,sha,argv[3]))return 2;
    fs::path assets=argv[5];auto gr=blob(assets/"swiss.bin"),sc=blob(assets/"scenic.bin"),water=blob(assets/"lakes.bin"),
        low=blob(assets/"terrain.bin"),hi=blob(argv[6]),shade=blob(assets/"close.bin");
    SwissGraph g;LakeShapes lakes;CloseRelief close;Book book;assert(book.begin() && g.begin(gr.data(),gr.size()) && g.beginScenery(sc.data(),sc.size()));
    assert(lakes.open(water.data(),water.size()) && close.open(shade.data(),shade.size()));
    std::vector<uint8_t> fb(field::Plane);CardInk card{fb.data(),{}};SheetInk ink{card};CardTracks rail;
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};for(int i=0;i<3;++i)card.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    Terrain field,sd,hybrid;for(auto d:{&field,&hybrid})assert(d->core.open({low.data(),low.size()}) && d->detail.open({hi.data(),hi.size()}));
    for(auto d:{&sd,&hybrid}){assert(d->europe.open(base.bytes()));d->regional=&fine;d->regionHeight=[](Terrain& d,int x,int y){return d.regional->load(x,y,d.grid);};}
    std::string name;Page p{};while(std::cin>>name>>p.x>>p.y>>p.scale>>p.ux>>p.uy){
        assert(name.find_first_not_of("abcdefghijklmnopqrstuvwxyz-")==std::string::npos && p.scale>0 && fabsf(p.ux*p.ux+p.uy*p.uy-1)<.0001f);
        float rx=p.scale*(270*fabsf(p.uy)+MapRows*.5f*fabsf(p.ux)),ry=p.scale*(270*fabsf(p.ux)+MapRows*.5f*fabsf(p.uy));
        for(std::string mode:{"field","badge","eu-local-vectors","card-only","field-ground","eu-ground"}){
            card.clear();SheetStats s{};int level=-2;
            if(mode=="field" || mode=="badge" || mode=="eu-local-vectors"){
                auto& d=mode=="field"?field:mode=="badge"?hybrid:sd;
                s=drawSwiss(g,card,p,false,false,&d,&lakes,mode=="eu-local-vectors"?nullptr:&close);assert(s.lines && s.names);
            }else{
                bool local=mode=="field-ground";s.contours=drawGround(local?field:sd,ink,p,rx,ry,s.tiles,local?&close:nullptr);
                if(mode=="card-only"){auto read=[&](uint32_t pg,uint8_t* b){return tracks.bytes().get(size_t(pg)*4096,b,4096);};
                    s.lines=rail.draw(card,p,tracks.len,read);level=rail.level;scaleNorth(card,p);}
            }
            assert(s.tiles);preview::save(fb.data(),argv[8],name+"-"+mode);
            std::cout<<name<<' '<<mode<<' '<<s.lines<<' '<<s.names<<' '<<s.summits<<' '<<s.water<<' '<<s.contours<<' '<<s.tiles<<' '<<level<<'\n';
        }
    }
}
