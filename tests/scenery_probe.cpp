// SPDX-License-Identifier: GPL-3.0-only
#include "regional_files.h"
#include "../firmware/atlas_pro/src/card_edition.h"
using namespace badge;
static CardScenery overlays;static MapBytes water,tracks;static CardTracks rail;
static CardScenery* scene(const Page& p){return overlays.prepare<SheetInk>(water,p)?&overlays:nullptr;}
static unsigned rails(CardInk& ink,const Page& p){return rail.draw(ink,p,tracks.len,[](uint32_t pg,uint8_t* b){return tracks.get(size_t(pg)*4096,b,4096);});}
static std::vector<uint8_t> blob(fs::path p){std::ifstream f(p,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv){
    if(argc==3 && std::string(argv[1])=="edition"){auto b=blob(argv[2]);badge::card::TerrainRef r;
        if(!badge::card::terrainRef((const char*)b.data(),b.size(),sha,r) || !r.scenery.bytes)return 2;
        std::cout<<r.gen<<' '<<r.scenery.bytes<<' '<<r.scenery.hash<<'\n';return 0;}
    if(argc!=4 && argc!=9)return 1; // scenery, output, mode; or scenery, output, root, catalogue, track, terrain, assets, digest
    uint64_t reads=0;Input input(argv[1],reads);water=input.bytes();
    std::vector<uint8_t> fb(field::Plane);CardInk card{fb.data(),{}};SheetInk ink{card};Book book;assert(book.begin());
    const char* fonts[]={"FONT","F024","F032"},*extra[]={"UX16","UX24","UX32"};for(int i=0;i<3;i++)card.faces[i]={book.diagnostic(fonts[i]).p,book.diagnostic(extra[i]).p};
    Terrain dem,hybrid;RegionalRelief fine;Files io{argv[3]};std::unique_ptr<Input> cat,r,base;SwissGraph g;LakeShapes lakes;CloseRelief close;
    std::vector<uint8_t> lakeData,shade,ground,fineGround;
    if(argc==9){cat=std::make_unique<Input>(argv[4],io.reads);r=std::make_unique<Input>(argv[5],io.reads);tracks=r->bytes();base=std::make_unique<Input>(argv[6],io.reads);
        assert(fine.open(cat->bytes(),&io,Files::open,sha,argv[8]) && dem.europe.open(base->bytes()));dem.regional=&fine;dem.regionHeight=[](Terrain& d,int x,int y){return d.regional->load(x,y,d.grid);};
        fs::path dir=argv[7];auto gr=blob(dir/"swiss.bin"),sc=blob(dir/"scenic.bin");assert(g.begin(gr.data(),gr.size()) && g.beginScenery(sc.data(),sc.size()));
        lakeData=blob(dir/"lakes.bin");shade=blob(dir/"close.bin");ground=blob(dir/"terrain.bin");fineGround=blob(dir/"../../examples/field-atlas/switzerland/terrain-detail.bin");
        assert(lakes.open(lakeData.data(),lakeData.size()) && close.open(shade.data(),shade.size()) && hybrid.core.open({ground.data(),ground.size()}) && hybrid.detail.open({fineGround.data(),fineGround.size()}));
        assert(hybrid.europe.open(base->bytes()));hybrid.regional=&fine;hybrid.regionHeight=dem.regionHeight;}
    std::string name;Page p{};while(std::cin>>name>>p.x>>p.y>>p.scale>>p.ux>>p.uy){
        assert(name.find_first_not_of("abcdefghijklmnopqrstuvwxyz-")==std::string::npos);card.clear();bool ok=scene(p);SheetStats s{};
        if(argc==4 && std::string(argv[3])=="reject"){assert(!ok && !overlays.paint(ink,p));continue;}
        assert(ok);unsigned w=overlays.paint(ink,p);preview::save(fb.data(),argv[2],name+"-water");
        if(argc==9){s=drawSwiss(g,card,p,false,false,&hybrid,&lakes,&close,{},rails,scene);preview::save(fb.data(),argv[2],name+"-badge");
            if(name=="walensee" || name=="genova"){auto expected=fb;
                drawSwiss(g,card,p,false,false,&hybrid,&lakes,&close);assert(fb==expected);}
            // Force card-only vectors also at the field reference camera.
            card.clear();float rx=p.scale*(270*fabsf(p.uy)+MapRows*.5f*fabsf(p.ux)),ry=p.scale*(270*fabsf(p.ux)+MapRows*.5f*fabsf(p.uy));unsigned nt=0;
            drawGround(dem,ink,p,rx,ry,nt);overlays.paint(ink,p);rails(card,p);}
        SheetStats labels{};sheetLabels([&](auto f){overlays.labels(p,f);},card,p,false,labels,[&](unsigned k,HitRect,HitRect,const char* s){
            std::cout<<"N "<<name<<' '<<k<<' ';for(auto c=(const unsigned char*)s;*c;c++){if(*c<128)std::cout<<*c;else{std::cout<<char(0xc0|(*c>>6))<<char(0x80|(*c&63));}}std::cout<<'\n';},true);
        scaleNorth(card,p);preview::save(fb.data(),argv[2],name+"-card");std::cout<<"S "<<name<<' '<<overlays.tiles<<' '<<overlays.bytes<<' '<<w<<' '<<labels.names<<' '<<labels.summits<<' '<<s.lines<<' '<<s.water<<' '<<s.names<<'\n';
    }
}
