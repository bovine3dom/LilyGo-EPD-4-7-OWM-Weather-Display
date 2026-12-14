// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/swiss_map.h"
#include "portrait_preview.h"
#include "../firmware/atlas_pro/src/rail_ribbon.h"
// The Arduino core supplies this macro. Exercise the same preprocessor
// environment for the packed source sampler on the host.
#define bit(i) (1UL << (i))
#include "../firmware/atlas_pro/src/map_scroll.h"
#undef bit
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
using namespace badge;
static std::vector<uint8_t> bytes(const char* path){std::ifstream f(path,std::ios::binary);assert(f);return {std::istreambuf_iterator<char>(f),{}};}
static Contacts one(int x,int y,int id=8){return {{{x,y},{0,0}},{uint8_t(id),0},1};}
static Contacts two(Point a,Point b,bool swap=false){
    Contacts c{{a,b},{3,8},2};if(swap){std::swap(c.p[0],c.p[1]);std::swap(c.id[0],c.id[1]);}return c;
}
static void locatorGlyph(){
    std::vector<uint8_t> fb(field::Plane,255);CardInk c{fb.data(),{}};SheetInk ink{c};ink.locator();
    int cx=Locate.x+Locate.w/2,cy=Locate.y+Locate.h/2;
    auto black=[&](int i,int j){int x=cx+i,y=cy+j;return bool(fb[(539-x)*120+y/8]&(128>>(y%8)));};
    assert(black(0,0) && !black(0,9) && black(0,14) && black(0,23) && !black(0,24) && !black(9,9));
    for(int j=-28;j<=28;++j)for(int i=-28;i<=28;++i)assert(black(i,j)==black(-j,i));
    assert(black(-31,0) && black(0,-31) && black(30,0) && black(0,30));
}
static void labelRules(){
    std::vector<uint8_t> fb(field::Plane);CardInk ink{fb.data(),{}};Page p{0,0,40,0,1,0,0,0,0};SheetStats s{};
    auto list=[&](auto label){auto put=[&](int x,int y,int k,const char* name){label(worldAt(p,x,y),k,230,(const uint8_t*)name,strlen(name));};
        put(100,300,1,"Town");put(117,300,2,"Hill behind town");put(310,600,2,"Tall");put(310,600,2,"Short");
        put(100,500,2,"Unknown");put(500,35,2,"Behind crosshair");put(250,915,2,"In footer");put(16,46,2,"Behind spinner");};
    std::vector<std::string> seen;sheetLabels(list,ink,p,true,s,[&](unsigned,HitRect,HitRect,const char* name){seen.emplace_back(name);});
    assert((seen==std::vector<std::string>{"Town","Tall","Unknown"}));assert(s.summits==2);
    auto bit=[&](int x,int y){return ink.fb[(539-x)*120+y/8]&(128>>(y%8));};
    assert(bit(310,595) && bit(305,604) && bit(315,604) && !bit(310,600) && !bit(315,595));
}
static void coastMask(Book& book,LakeShapes& lakes){
    // Published station locations and offshore points on both sides of the border.
    struct PointOnMap {double x,y;bool wet;};
    PointOnMap sites[]={{7.264,43.676,true},{7.262,43.705,false},{7.435,43.728,true},{7.418,43.740,false},
        {7.606,43.779,true},{7.609,43.797,false},{7.784,43.801,true},{7.778,43.838,false},
        {8.921,44.370,true},{8.921,44.417,false},{8.226,44.026,false}}; // Gallinara is an island.
    for(auto site:sites)for(float x:{0.f,.6f}){
        auto w=book.project(site.x,site.y);Page p{int(w.x),int(w.y),12,x,x?.8f:1.f,0,0,0,0};
        lakes.fill(p,[](int,int){});bool wet=lakes.mask.get()[(MapRows/2)*LakeShapes::Stride+270/8]&(1<<(270%8));
        if(wet!=site.wet)std::cerr<<"Water mask: "<<site.x<<","<<site.y<<" got "<<wet<<"\n";
        assert(wet==site.wet);
    }
}
static void scrollPixels(){
    std::vector<uint8_t> src(field::Plane),dst(field::Plane);for(unsigned i=0;i<src.size();++i)src[i]=uint8_t(i*97u^(i>>3));
    auto bit=[](const auto& buf,int x,int y){return bool(buf[(539-x)*120+y/8]&(128>>(y%8)));};
    Page p{0,0,4,0,1,0,0,0,0};ScrollSheet s;s.capture(src.data(),p,MapRows-TripRows,true);assert(s.saved);
    for(int dx:{-26,3,33})for(int dy=-10;dy<=10;++dy){
        std::fill(dst.begin(),dst.end(),0);Page q=p;q.x+=4*dx;q.y-=4*dy;assert(s.translate(dst.data(),q,MapRows));
        for(int x=0;x<540;x+=7)for(int y=0;y<960;y+=5){int sx=x+dx,sy=y+dy;
            int top=sx<129?32:0;if(sx>=Locate.x && sx<Locate.x+Locate.w)top=66;int low=std::max(0,top-dy);
            if(x>=Locate.x && x<Locate.x+Locate.w)low=std::max(low,66);
            bool copied=sx>=0 && sx<540 && y>=(low+7)/8*8 && y<std::min(MapRows,MapRows-TripRows-dy)/8*8;
            assert(bit(dst,x,y)==(copied && bit(src,sx,sy)));}
    }
    auto q=p;q.scale*=2;assert(!s.translate(dst.data(),q,MapRows));q=p;q.ux=1;q.uy=0;assert(!s.translate(dst.data(),q,MapRows));
    for(auto camera:{q,Page{36,28,2,.6f,.8f,0,0,0,0},Page{-16,4,8,-.8f,.6f,0,0,0,0}}){
        std::fill(dst.begin(),dst.end(),0);assert(s.transform(dst.data(),camera,MapRows));
        std::vector<uint8_t> bare(field::Plane,0xaa);
        assert(s.transform(bare.data(),camera,MapRows,src.data()));
        for(int x=0;x<540;x+=7)for(int y=0;y<960;y+=5){
            auto a=p.pixel(worldAt(camera,x,y));int sx=lroundf(a.x),sy=lroundf(a.y);
            // The preview uses fixed-point increments between sample centres.
            if(fabsf(a.x-sx)>.36f || fabsf(a.y-sy)>.36f)continue;
            bool inside=sx>=0 && sx<540 && sy>=0 && sy<MapRows-TripRows && y<MapRows &&
                !(x>=Locate.x && x<Locate.x+Locate.w && y<66);
            assert(bit(bare,x,y)==(inside?bit(src,sx,sy):!(y%2)));
            bool valid=inside &&
                !(sx<129 && sy<32) && !(sx>=Locate.x && sx<Locate.x+Locate.w && sy<66);
            assert(bit(dst,x,y)==(valid && bit(src,sx,sy)));
        }
    }
    s.forget();assert(!s.translate(dst.data(),p,MapRows) && !s.transform(dst.data(),p,MapRows));free(s.saved);
}
static void gestures(){
    labelRules();scrollPixels();
    locatorGlyph();
    Page p{1234,-5164,3.2f,.6f,.8f,0,0,0,0},q=p;MapGesture g;
    auto w=worldAt(p,230,540);assert(!g.update(one(230,540),p,q));
    assert(!g.update(one(233,538),p,q));assert(g.update(one(270,520),p,q));
    auto u=q.pixel(w);assert(field::norm(u-field::V{270,520})<.4f);
    g.end();p=q;
    auto a=worldAt(p,200,400),b=worldAt(p,300,400);
    assert(!g.update(two({200,400},{300,400}),p,q));
    assert(g.update(two({260,330},{260,530},true),p,q));assert(fabsf(q.scale-p.scale*.5f)<.001f);
    assert(field::norm(q.pixel(a)-field::V{260,330})<.6f && field::norm(q.pixel(b)-field::V{260,530})<.6f);
    p=q;assert(!g.update(one(260,530),p,q));assert(g.update(one(290,520),p,q));
    assert(field::norm(q.pixel(b)-field::V{290,520})<.8f);g.end();assert(!g.moving());
    // The same drag stays inside the installed edition. A missing card restores the field bounds.
    Page highlands{-1080000,1060000,40,0,1,0,0,0,0};ChartBounds europe{-2580480,-1462272,2961407,2777087};
    g.end();assert(!g.update(one(180,420),highlands,q,europe));assert(g.update(one(220,460),highlands,q,europe));
    assert(q.x==highlands.x-1600 && q.y==highlands.y+1600);g.end();
    assert(!g.update(one(180,420),highlands,q));assert(g.update(one(220,460),highlands,q) && q.x==-340000 && q.y==150000);
    p=countryPage();for(auto v:{field::V{0,1},field::V{-1,0}}){auto a=worldAt(p,42,726);assert(field::norm(p.pixel(a)-field::V{42,726})<.01f);
        field::Pose pose{a,v,27,0,field::Tracked};auto camera=followPage(pose,a+v*620,false,nullptr);
        auto at=camera.pixel(a);assert(at.x>269 && at.x<271 && at.y>618 && at.y<622);}
}
int main(int argc,char** argv){
    assert(argc>=2);gestures();Book book;assert(book.begin());
    std::ifstream in(argv[1],std::ios::binary);std::vector<uint8_t> data{std::istreambuf_iterator<char>(in),{}};
    SwissGraph g;assert(!g.begin(data.data(),8));assert(!g.begin(data.data(),data.size()-1));assert(g.begin(data.data(),data.size()));
    assert(g.nodeCount()>45000 && g.edgeCount()>50000 && g.cellSize()==192);
    // Compare each two-bit sample to the checksum of the original
    // monolithic Swiss/Riviera overview. Exercise cache eviction in both axes.
    auto start=data.data()+32+val<uint32_t>(data.data()+20)+val<uint32_t>(data.data()+24);
    if(!memcmp(start,"SHD1",4)){
        int left=val<int32_t>(start+4),bottom=val<int32_t>(start+8);
        unsigned w=val<uint32_t>(start+12),h=val<uint32_t>(start+16);
        std::vector<uint8_t> pixels(w*h/4);
        for(unsigned j=0;j<h;++j)for(unsigned i=0;i<w;++i)
            pixels[(j*w+i)/4]|=g.tone(left+int(i)*192,bottom+int(j)*192)<<(6-2*(i%4));
        assert(mapCrc(pixels.data(),pixels.size())==0x332e8ec7);
        assert(!g.tone(left-1,bottom) && !g.tone(left+int(w)*192,bottom));
    }
    bool scenery=argc>3;
    if(scenery){
        std::ifstream f(argv[3],std::ios::binary);std::vector<uint8_t> layer{std::istreambuf_iterator<char>(f),{}};
        assert(layer.size()>8 && !g.beginScenery(layer.data(),layer.size()/2) && g.beginScenery(layer.data(),layer.size()));
        unsigned peaks=0;int last=INT32_MAX;bool low=false,missing=false;
        g.labels([&](field::V,unsigned k,unsigned,const uint8_t* s,unsigned n){
            if(k!=2){assert(!peaks);return;}++peaks;std::string name((const char*)s,n);int h=-32768;
            if(name.size()>2 && name.substr(name.size()-2)==" m")h=std::stoi(name.substr(name.rfind(' ',name.size()-3)+1));
            low|=name=="Uetliberg 870 m";missing|=h==-32768;assert(h<=last);last=h;
        });assert(peaks>7000 && low && missing);
    }
    Terrain terrain;LakeShapes lakes;CloseRelief close;bool enhanced=argc>=7;
    std::vector<uint8_t> shade;if(argc>7){shade=bytes(argv[7]);assert(close.open(shade.data(),shade.size()) && close.tiles()>=344);}
    std::vector<uint8_t> core,fine,shores;
    if(enhanced){core=bytes(argv[4]);fine=bytes(argv[5]);shores=bytes(argv[6]);
        assert(!lakes.open(shores.data(),shores.size()-1) && lakes.open(shores.data(),shores.size()) && lakes.count>200);
        assert(!terrain.core.open({core.data(),core.size()-1,nullptr}) && terrain.core.open({core.data(),core.size(),nullptr}));
        assert(lakes.seaStrips>1);coastMask(book,lakes);
        assert(terrain.detail.open({fine.data(),fine.size(),nullptr}));assert(terrain.core.count()==904 && terrain.detail.count()==446);
        auto m=book.project(9.205,47.120);int x=int(floorf(m.x/ElevGrid::Side)),y=int(floorf(m.y/ElevGrid::Side));
        assert(terrain.load(x,y) && terrain.grid.cell==96);int cx=int((m.x-terrain.grid.x)/96),cy=int((m.y-terrain.grid.y)/96);
        assert(terrain.grid.height(cx,cy)*4>=410 && terrain.grid.height(cx,cy)*4<=445);
        // Keep a usable core tile if fine data is absent or one compressed block fails CRC.
        auto idx=fine.data()+32;for(unsigned i=0;i<terrain.detail.count();++i,idx+=20)if(val<int16_t>(idx)==x && val<int16_t>(idx+2)==y)break;
        size_t off=val<uint32_t>(idx+8);fine.at(off)^=128;terrain.grid.cached=nullptr;
        assert(terrain.load(x,y) && terrain.grid.cell==192);fine.at(off)^=128;assert(terrain.load(x,y) && terrain.grid.cell==96);
    }
    for(unsigned i=0;i<g.edgeCount();++i){auto e=g.edge(i);auto a=g.node(e.a),b=g.node(e.b),mid=(a+b)*.5f;
        assert(field::norm(b-a)>0 && field::norm(b-a)<384);
        if(i%211==0){int found=0;g.nearby(mid,1,[&](int j){found+=j==int(i);});assert(found==1);}
    }
    const char* font[]={"FONT","F024","F032"},*ext[]={"UX16","UX24","UX32"};
    std::vector<uint8_t> plane(field::Plane+64,0xad);CardInk c{plane.data()+32,{}};
    for(int i=0;i<3;++i)c.faces[i]={book.diagnostic(font[i]).p,book.diagnostic(ext[i]).p};
    auto save=[&](Page page,bool manual,const char* name){auto s=drawSwiss(g,c,page,manual,false,enhanced?&terrain:nullptr,enhanced?&lakes:nullptr,&close);
        assert(s.lines && s.names);std::cout<<name<<" edges="<<s.lines<<" labels="<<s.names<<" summits="<<s.summits<<" water="<<s.water<<" contours="<<s.contours<<" tiles="<<s.tiles<<"\n";
        SheetStats labels;std::vector<HitRect> occ={{4,4,125,28}};if(manual)occ.push_back(Locate);
        sheetLabels([&](auto f){mapNames(g,page,enhanced?&lakes:nullptr,f);},c,page,manual,labels,[&](unsigned,HitRect r,HitRect mark,const char* text){
            assert(r.w==4+(r.h-4)/2*int(strlen(text)) && r.y+r.h<=MapRows-TripRows-3);
            for(auto q:{r,mark}){if(!q.w)continue;for(auto old:occ)assert(!overlaps(old,q));occ.push_back(q);}
        });assert(labels.names==s.names && labels.summits==s.summits);
        // Blank inset, preserved instrument slots, intact guards.
        auto black=[&](int x,int y){return c.fb[(539-x)*120+y/8]&(128>>(y%8));};
        for(int x=0;x<540;++x)for(int y=952;y<960;++y)assert(!black(x,y));
        for(int x=StatusX;x<ClockX+40;++x)for(int y=StatusY;y<StatusY+16;++y)assert(!black(x,y));
        for(int i=0;i<32;++i)assert(plane[i]==0xad && plane[field::Plane+32+i]==0xad);
        if(argc>2)preview::save(c.fb,argv[2],name);
        return s;
    };
    // Check an overlapping pair, a separate peak and the restoration of every moving layer.
    {
        auto project=[&](float x){return book.routePose(x,1,0,field::Coasting);};
        auto centre=project(70000);Page p=followPage(centre,centre.p,false,nullptr);p.scale=4;
        for(bool manual:{false,true}){
            if(manual){p.ux=.6f;p.uy=.8f;}
            LabelFrames names;ServiceLabels service;service.protect=&names;
            drawSwiss(g,c,p,manual,false,&terrain,&lakes,&close,service);
            ridebook::PositionDensity d;d.add({},70000,180,.55f,false);d.add({},69800,180,.2f,false);d.add({},71100,110,.25f,false);
            std::vector<uint8_t> layer(field::Plane+32,0xad),frame(field::Plane);
            auto ink=layer.data()+16;
            unsigned n=drawRibbon(ink,c.fb,p,names,manual,MapRows-TripRows,d,book.routeLength(),project);assert(n>40);
            for(unsigned k=0;k<names.n;++k){
                auto r=names.rects[k];
                for(int x=r.x;x<r.x+r.w;++x)for(int y=r.y;y<r.y+r.h;++y){
                    int j=(539-x)*120+y/8;assert(ink[j]==c.fb[j]);}
            }
            for(int j=0;j<540;++j)assert(!memcmp(ink+120*j+112,c.fb+120*j+112,8));
            for(int i=0;i<16;++i)assert(layer[i]==0xad && layer[field::Plane+16+i]==0xad);
            field::Marker marker(ink,frame.data(),MapRows-TripRows,540);
            auto uv=p.pixel(centre.p);
            marker.move(int(uv.y),539-int(uv.x),field::headingFor(p.panelDir(centre.d)),true);
            if(argc>2)preview::save(frame.data(),argv[2],manual?"density-rotate":"density-map");
            marker.move(-40,-40,0,true);assert(!memcmp(ink,frame.data(),field::Plane));
            assert(!drawRibbon(ink,c.fb,p,names,manual,MapRows,{},book.routeLength(),project) && !memcmp(ink,c.fb,field::Plane));
            // An approaching service can already have a large point mass
            // at a platform. Keep the whole approach on its real side.
            using ridebook::MotionLaw;
            assert(ribbonWidth(0)==0 && ribbonWidth(1)==17 && ribbonWidth(1.f/512)>0);
            for(int j=0;j<=1000;++j)assert(ribbonWidth(j*.001f)==int(lroundf(17*cbrtf(j*.001f))));
            for(int dir:{-1,1}){
                float x[MotionLaw::Cells+1];
                for(int j=0;j<=MotionLaw::Cells;++j)
                    x[j]=70000+dir*std::min(0.f,-148+420*MotionLaw::z(j));
                d.clear();d.project({},x,{},1,dir,false,false);
                assert(d.median()==70000-dir*148 && d.probability(69999,70001)>.34f);
                auto sample=[&](float s){
                    // Half a pixel at the call is shared with the last incoming slice.
                    assert((s-70000)*dir<=p.scale*.51f);
                    return project(s);
                };
                unsigned count=drawRibbon(ink,c.fb,p,names,manual,MapRows-TripRows,d,book.routeLength(),sample);
                std::cout<<"Asymmetric ribbon: dir="<<dir<<" strokes="<<count<<std::endl;
                assert(count>100);
                if(argc>2 && dir==1 && !manual){
                    auto at=project(d.median());auto z=p.pixel(at.p);
                    field::Marker tip(ink,frame.data(),MapRows-TripRows,540);
                    tip.move(int(z.y),539-int(z.x),field::headingFor(p.panelDir(at.d)),true);
                    preview::save(frame.data(),argv[2],"density-stop");
                }
            }
        }
    }
    save(countryPage(),false,"switzerland");save(rivieraPage(),false,"liguria");
    // All four instruments must fit the longest supported strings, on both footer layouts.
    for(bool trip:{false,true}){
        if(trip)reserveTripStrip(c.fb);
        char status[37];h752::footer(status,999,100,{h752::Flow::Drain,65534,true},false,true);
        assert(strlen(status)<=StatusCells);
        auto old=std::vector<uint8_t>(c.fb,c.fb+field::Plane);
        book.status(c.fb,status,trip);book.height(c.fb,"~-450m",trip);book.clock(c.fb,"23:59",trip);
        auto bit=[&](const uint8_t* f,int x,int y){return f[(539-x)*120+y/8]&(128>>(y%8));};
        unsigned changed[3]{};int top=StatusY-(trip?TripRows:0);
        for(int x=0;x<540;++x)for(int y=0;y<960;++y)if(bit(c.fb,x,y)!=bit(old.data(),x,y)){
            assert(y>=top && y<top+16);
            if(x>=StatusX && x<StatusX+8*StatusCells)++changed[0];
            else if(x>=HeightX && x<HeightX+8*HeightCells)++changed[1];
            else {assert(x>=ClockX && x<ClockX+8*ClockCells);++changed[2];}
        }
        assert(changed[0] && changed[1] && changed[2]);
        if(argc>2)preview::save(c.fb,argv[2],trip?"rail-height-trip":"rail-height-map");
        book.height(c.fb,"",trip);for(int x=HeightX;x<HeightX+8*HeightCells;++x)for(int y=top;y<top+16;++y)assert(!bit(c.fb,x,y));
        std::copy(old.begin(),old.end(),c.fb);
    }
    struct Site{double lon,lat;const char* name;};Site sites[]={{7.5894,47.5474,"basel"},{7.438,46.949,"bern"},{8.310,47.050,"luzern"},{8.540,47.378,"zurich"},
        {8.5494,47.0490,"arth-goldau"},{9.8210,46.7918,"davos"},{9.2045,45.4863,"milano"},
        {8.9212,44.4174,"genova"},{7.7840193,43.826132,"sanremo"},{7.6102,43.7926,"ventimiglia"},{7.2619,43.7046,"nice"}};
    for(auto site:sites){
        auto raw=book.project(site.lon,site.lat);float nearest=10000;
        g.nearby(raw,180,[&](int j){auto e=g.edge(j);auto a=g.node(e.a),d=g.node(e.b)-a;
            float t=std::clamp(field::dot(raw-a,d)/field::dot(d,d),0.f,1.f);nearest=std::min(nearest,field::norm(raw-(a+d*t)));});
        assert(nearest<175);Page p{int(raw.x),int(raw.y),4,0,1,0,0,0,0};save(p,true,site.name);
        p.scale=40;auto stats=save(p,false,(std::string(site.name)+"-terrain").c_str());
        if(lakes.seaStrips && site.lat<44.5)assert(stats.water>0 && stats.tiles && stats.contours);
        if(std::string(site.name)=="sanremo" || std::string(site.name)=="nice"){
            p.scale=12;p.ux=.6f;p.uy=.8f;save(p,false,(std::string(site.name)+"-coast").c_str());
        }
    }
    if(scenery){
        for(auto site:std::vector<Site>{{9.205,47.120,"walensee-browse"},{8.590,46.605,"gotthard-browse"},{9.822,46.799,"davos-browse"},{8.958,45.986,"lugano-browse"}}){
            auto v=book.project(site.lon,site.lat);Page p{int(v.x),int(v.y),40,.6f,.8f,0,0,0,0};auto s=save(p,true,site.name);
            assert(s.summits && s.water && (!enhanced && std::string(site.name)=="lugano-browse"?s.contours==0:s.contours>0));
        }
        Page page{16786,1325,40,.9991540313f,-.0411237851f,70000,2,0,0}; // original page 139: identical centre, bearing, scale
        if(book.diagnostic("PRT2").len){Location loc;auto a=book.replay(0,loc);int printed=book.choose(a,loc,true);
            assert(printed>0 && book.load(printed,c.fb));page=book.page(printed);if(argc>2)preview::save(c.fb,argv[2],"walensee-printed");}
        auto s=save(page,false,"walensee-same-camera");assert(s.summits && s.contours && s.water);
    }
    std::cout<<"Drag, rotated pinch, ID reorder, topology, live map coverage, inset and instruments OK\n";
}
