// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/swiss_map.h"
#include "portrait_preview.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
using namespace badge;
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
static void gestures(){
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
    p=countryPage();for(auto v:{field::V{0,1},field::V{-1,0}}){auto a=worldAt(p,42,726);assert(field::norm(p.pixel(a)-field::V{42,726})<.01f);
        field::Pose pose{a,v,27,0,field::Tracked};auto camera=followPage(pose,a+v*620,false,nullptr);
        auto at=camera.pixel(a);assert(at.x>269 && at.x<271 && at.y>618 && at.y<622);}
}
int main(int argc,char** argv){
    assert(argc>=2);gestures();Book book;assert(book.begin());
    std::ifstream in(argv[1],std::ios::binary);std::vector<uint8_t> data{std::istreambuf_iterator<char>(in),{}};
    SwissGraph g;assert(!g.begin(data.data(),8));assert(!g.begin(data.data(),data.size()-1));assert(g.begin(data.data(),data.size()));
    assert(g.nodeCount()>45000 && g.edgeCount()>50000 && g.cellSize()==192);
    for(unsigned i=0;i<g.edgeCount();++i){auto e=g.edge(i);auto a=g.node(e.a),b=g.node(e.b),mid=(a+b)*.5f;
        assert(field::norm(b-a)>0 && field::norm(b-a)<384);
        if(i%211==0){int found=0;g.nearby(mid,1,[&](int j){found+=j==int(i);});assert(found==1);}
    }
    const char* font[]={"FONT","F024","F032"},*ext[]={"UX16","UX24","UX32"};
    std::vector<uint8_t> plane(field::Plane+64,0xad);CardInk c{plane.data()+32,{}};
    for(int i=0;i<3;++i)c.faces[i]={book.diagnostic(font[i]).p,book.diagnostic(ext[i]).p};
    auto save=[&](Page page,bool manual,const char* name){auto s=drawSwiss(g,c,page,manual);
        assert(s.lines && s.names);std::cout<<name<<" edges="<<s.lines<<" labels="<<s.names<<"\n";
        // Blank inset, preserved instrument slots, intact guards.
        auto black=[&](int x,int y){return c.fb[(539-x)*120+y/8]&(128>>(y%8));};
        for(int x=0;x<540;++x)for(int y=952;y<960;++y)assert(!black(x,y));
        for(int x=StatusX;x<ClockX+40;++x)for(int y=StatusY;y<StatusY+16;++y)assert(!black(x,y));
        for(int i=0;i<32;++i)assert(plane[i]==0xad && plane[field::Plane+32+i]==0xad);
        if(argc>2)preview::save(c.fb,argv[2],name);
    };
    save(countryPage(),false,"switzerland");save(rivieraPage(),false,"liguria");
    struct Site{double lon,lat;const char* name;};Site sites[]={{7.5894,47.5474,"basel"},{7.438,46.949,"bern"},{8.310,47.050,"luzern"},{8.540,47.378,"zurich"},
        {8.5494,47.0490,"arth-goldau"},{9.8210,46.7918,"davos"},{9.2045,45.4863,"milano"},
        {8.9212,44.4174,"genova"},{7.7840193,43.826132,"sanremo"},{7.6102,43.7926,"ventimiglia"},{7.2619,43.7046,"nice"}};
    for(auto site:sites){
        auto raw=book.project(site.lon,site.lat);float nearest=10000;
        g.nearby(raw,180,[&](int j){auto e=g.edge(j);auto a=g.node(e.a),d=g.node(e.b)-a;
            float t=std::clamp(field::dot(raw-a,d)/field::dot(d,d),0.f,1.f);nearest=std::min(nearest,field::norm(raw-(a+d*t)));});
        assert(nearest<175);Page p{int(raw.x),int(raw.y),4,0,1,0,0,0,0};save(p,true,site.name);
        p.scale=40;save(p,false,(std::string(site.name)+"-terrain").c_str());
    }
    std::cout<<"Drag, rotated pinch, ID reorder, topology, live map coverage, inset and instruments OK\n";
}
