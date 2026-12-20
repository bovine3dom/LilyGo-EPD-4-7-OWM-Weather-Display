// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/page_feedback.h"
#include "../firmware/atlas_pro/src/book.h"
#include "../firmware/atlas_pro/src/trip_screens.h"
#include "portrait_preview.h"
#include <array>
#include <cassert>
#include <future>
#include <iostream>
#include <vector>
using namespace badge;
using Pixels=std::array<uint8_t,64800>;
struct Panel {
    Pixels pixels{};bool idle=true;unsigned writes=0;
    bool isIdle()const{return idle;}
    void paintLater(const uint8_t* f){std::copy_n(f,pixels.size(),pixels.begin());++writes;}
};
struct Bench {
    Panel panel;Pixels clean{},scratch{},page{};PageFeedback<Panel> ui{panel,clean.data(),scratch.data()};HitPage hit;
    Bench(){for(size_t i=0;i<page.size();++i)page[i]=static_cast<uint8_t>(i*31^(i>>3));hit.view=View::Menu;publish();}
    void publish(uint32_t now=0){assert(ui.publish(page.data(),hit,now));}
    void down(int x,int y,uint32_t at,unsigned n=1){Contacts c{{{x,y},{x+12,y+10}},{1,2},n};ui.touch(TouchReport::Down,c,at);}
    void up(uint32_t at){ui.touch(TouchReport::Up,{},at);}
    void finger(uint32_t at){down(95,menuRow(2).y+28,at);up(at+24);}
};
static bool bit(const Pixels& p,int x,int y){return p[(539-x)*120+y/8]&(128>>(y%8));}
static void only(const Pixels& a,const Pixels& b,HitRect r,HitRect s={}){
    unsigned n=0;for(int y=0;y<960;++y)for(int x=0;x<540;++x)if(bit(a,x,y)!=bit(b,x,y)){++n;assert(r.hit(x,y) || s.hit(x,y));}assert(n);
}
static void stalled(const std::string& dest){
    Bench b;Book book;assert(book.begin());auto places=book.stationPlaces();assert(places.len>4 && places.p);
    Face faces[3];const char* ascii[]={"FONT","F024","F032"},*latin[]={"UX16","UX24","UX32"};
    for(int i=0;i<3;++i)faces[i]={book.diagnostic(ascii[i]).p,book.diagnostic(latin[i]).p};
    CardInk ink{b.page.data(),{faces[0],faces[1],faces[2]}};drawMenu(ink,Choice::Rail);b.publish();auto menu=b.page;
    Pixels copy;assert(b.ui.settled(copy.data(),View::Menu) && copy==b.panel.pixels);
    assert(!b.ui.settled(copy.data(),View::Trip));
    b.panel.idle=false;assert(!b.ui.settled(copy.data(),View::Menu));b.panel.idle=true;
    constexpr unsigned item=unsigned(Choice::Terrain);auto row=menuRow(item);
    b.ui.load(0,false); // The application already started a redraw when the finger arrived.
    std::promise<void> blocked,flashed;auto gate=flashed.get_future();auto started=blocked.get_future();
    auto foreground=std::async(std::launch::async,[&]{
        started.get();b.down(92,row.y+27,24);only(menu,b.panel.pixels,row);auto first=b.panel.pixels;
        b.down(93,row.y+28,48);assert(b.panel.pixels==first);b.up(72);
        only(first,b.panel.pixels,Spinner);preview::save(b.panel.pixels.data(),dest,"loading-terrain");
        assert(b.ui.waiting());for(int i=1;i<=5;++i)b.ui.tick(72+i*200);
        flashed.set_value();
    });
    // The application owns this half-drawn destination. Its thread cannot pump input or animation.
    b.page.fill(0x5a);blocked.set_value();gate.get();foreground.get();assert(b.clean==menu);
    auto ack=b.panel.pixels;assert(!b.ui.publish(b.page.data(),b.hit,1090) && b.panel.pixels==ack);
    auto a=b.ui.take(1100);assert(a.kind==UiAction::Touch && a.target.tap==Tap::Row && a.target.i==item && a.from==View::Menu);
    assert(b.ui.take(1101).kind==UiAction::None);
    std::promise<void> painted;auto finish=painted.get_future();
    auto spinner=std::async(std::launch::async,[&]{
        for(unsigned i=1;i<=15;++i){auto old=b.panel.pixels;b.ui.tick(1100+i*200);only(old,b.panel.pixels,Spinner);}
        painted.set_value();
    });
    b.page.fill(0xa5);finish.get();spinner.get();assert(b.clean==menu);
    b.hit.view=View::Terrain;b.hit.canDrag=true;b.publish(4200);assert(b.ui.timing().pageMs==4200-72 && b.ui.timing().steps==20);only(b.page,b.panel.pixels,Spinner);
    b.panel.idle=false;auto landing=b.panel.pixels;b.page[20000]^=0xff;b.publish();assert(b.panel.pixels==landing);
    b.down(200,460,4700);b.up(4724);assert(!b.ui.waiting());
    b.ui.tick(4999);assert(b.panel.pixels==landing);b.panel.idle=true;b.ui.tick(5010);assert(b.panel.pixels==b.page);
    auto n=b.panel.writes;b.ui.tick(20000);assert(n==b.panel.writes);
    std::cout<<"Stalled renderer: terrain press acknowledged on old menu, 15 spinner steps in 3 simulated seconds, latest clean frame restored.\n";
}
static void timing(){
    Bench b;constexpr uint32_t start=UINT32_MAX-47;auto old=b.page;b.finger(start);auto n=b.panel.writes;
    b.finger(start+28);assert(b.panel.writes==n); // A second tap on the busy page cannot queue another action.
    b.panel.idle=false;assert(b.ui.take(start+54).kind==UiAction::None);
    assert(b.ui.take(start+500).kind==UiAction::None && b.panel.writes==n);
    b.panel.idle=true;assert(b.ui.take(start+524).kind==UiAction::Touch);assert(!b.ui.waiting());
    b.publish();b.ui.tick(start+525);assert(b.panel.pixels==old);
    // An automatic cache hit and ordinary marker frames do not animate. A slow automatic reframe does.
    n=b.panel.writes;b.ui.load(1100,false);b.ui.tick(1299);assert(b.panel.writes==n);b.publish();assert(b.panel.pixels==old);
    b.ui.load(2000,false);b.ui.tick(2200);only(old,b.panel.pixels,Spinner);b.ui.tick(2210);n=b.panel.writes;
    b.ui.tick(2399);assert(n==b.panel.writes);b.publish();b.ui.tick(2401);assert(b.panel.pixels==old);
    b.ui.load(3000,true);only(old,b.panel.pixels,Spinner);b.publish();b.ui.tick(3001);assert(b.panel.pixels==old);
    // The clear waveform owns the physical panel. Preserve a brief touch through it and replay feedback first.
    b.ui.beginClear();n=b.panel.writes;b.finger(4000);assert(b.ui.waiting() && n==b.panel.writes);
    assert(!b.ui.publish(old.data(),b.hit,4200));assert(b.ui.take(4200).kind==UiAction::None);b.ui.endClear();only(old,b.panel.pixels,menuRow(2),Spinner);
    b.panel.idle=false;assert(b.ui.take(4201).kind==UiAction::None);b.panel.idle=true;assert(b.ui.take(4210).kind==UiAction::Touch);
    b.publish();b.ui.tick(4220);n=b.panel.writes;b.ui.reset();b.finger(5000);b.ui.tick(9999);assert(!b.ui.waiting() && b.panel.writes==n);
    b.ui.seed(old.data());b.publish();b.ui.mute(true);n=b.panel.writes;b.finger(20000);assert(b.ui.take(20025).kind==UiAction::Touch && n==b.panel.writes);
}
static void gestures(){
    Bench b;b.down(90,175,10);b.down(90,235,34);assert(b.panel.pixels==b.page);b.up(58);assert(!b.ui.waiting());
    auto n=b.panel.writes;b.down(90,106,82);b.up(106);assert(b.panel.writes==n && !b.ui.waiting());
    b.down(90,175,130);b.ui.touch(TouchReport::Cancel,{},154);b.down(90,175,178);b.up(202);assert(b.panel.pixels==b.page && !b.ui.waiting());
    b.hit.view=View::Rail;b.hit.canDrag=b.hit.manual=true;b.publish();n=b.panel.writes;
    b.down(240,400,300);b.down(246,405,324);b.down(240,400,348);b.up(372);assert(!b.ui.waiting() && n==b.panel.writes);
    Contacts c;assert(b.ui.motion(c) && c.p[0].x==240);assert(b.ui.motion(c) && c.n==1);assert(b.ui.motion(c) && !c.n);assert(!b.ui.motion(c));
    b.down(240,400,420);b.down(240,400,444,2);b.up(468);assert(!b.ui.waiting() && n==b.panel.writes);
    b.down(510,34,500);only(b.page,b.panel.pixels,Locate);b.up(524);assert(b.ui.take(624).target.tap==Tap::Follow);b.publish();b.ui.tick(625);
    b.hit.extra=true;b.publish();b.down(40,904,700);only(b.page,b.panel.pixels,{0,896,8,56},{532,896,8,56});b.up(724);
    assert(b.ui.take(824).target.tap==Tap::Picker);b.publish();b.ui.tick(825);
    b.ui.touch(TouchReport::Home,{},900);b.ui.touch(TouchReport::Home,{},901);auto home=b.ui.take(1000);assert(home.kind==UiAction::Home);b.publish();b.ui.tick(1001);
    b.hit.view=View::Power;b.hit.canDrag=false;b.publish();n=b.panel.writes;b.down(354,705,1100);b.up(1124);assert(!b.ui.waiting() && b.panel.writes==n);
    b.hit.view=View::BatteryTest;b.publish();n=b.panel.writes;b.down(80,707,1200);b.up(1224);assert(!b.ui.waiting() && b.panel.writes==n);
    b.hit.testing=true;b.publish();b.down(440,900,1300);b.up(1324);assert(b.ui.take(1424).target.tap==Tap::TestStop);
}
static void typing(){
    {
        // Departure SD reads are still in progress when the second keyboard
        // arrives. Fixed keys must stay live while the list has zero rows.
        Bench b;
        b.hit.view=View::Board;b.hit.rows=5;b.publish();
        b.panel.idle=false;b.ui.load(101,true);
        b.hit.view=View::Alight;b.hit.rows=0;b.publish(102);b.ui.load(102,false);
        uint32_t t=130;
        for(unsigned i:{2u,5u,27u,6u}){
            auto r=keyRect(View::Alight,i);
            b.down(r.x+15,r.y+15,t);b.up(t+12);t+=35;
        }
        b.hit.rows=247;
        assert(b.ui.waiting() && !b.ui.publish(b.page.data(),b.hit,t));
        auto batch=b.ui.takeEdits();
        assert(!b.ui.takeEdits().edits && !b.ui.leavingSearch());
        assert(batch.from==View::Alight && batch.edits==4 && batch.keys[0]==2 &&
               batch.keys[1]==5 && batch.keys[2]==27 && batch.keys[3]==6);
        b.hit.rows=6;b.publish(t+5);
        assert(!b.ui.waiting());
    }
    for(auto view:{View::Board,View::Alight,View::SetClock}){
        Bench b;b.hit.view=view;b.hit.rows=5;b.publish();
        uint32_t t=UINT32_MAX-40;
        auto key=[&](unsigned i){auto r=keyRect(view,i);
            b.down(r.x+18,r.y+20,t);b.up(t+19);t+=35;};
        auto old=b.panel.pixels;b.panel.idle=false;
        key(1);only(old,b.panel.pixels,keyRect(view,1));
        auto first=b.ui.take(t);
        assert(first.from==view && first.edits==1 && first.keys[0]==1 && !b.ui.waiting());
        // The application is still searching. Type ahead with a repeated
        // key and a correction while the panel is also busy.
        unsigned erase=view==View::SetClock?9:27;
        key(3);key(3);key(erase);key(2);
        auto result=view==View::SetClock?keyRect(view,11):resultRow(view,0);
        b.down(result.x+20,result.y+10,t);b.up(t+19);t+=35;
        assert(b.ui.waiting() && !b.ui.publish(b.page.data(),b.hit,t));
        auto a=b.ui.take(t);assert(a.from==view && a.edits==4 && a.keys[0]==3 && a.keys[1]==3 &&
            a.keys[2]==erase && a.keys[3]==2 && !b.ui.waiting());
        auto r=keyRect(view,4);b.down(r.x+20,r.y+20,t);
        b.hit.rows=1;b.publish(t+5);b.up(t+19);t+=35;
        assert(b.ui.take(t).keys[0]==4);
        b.publish(t);
        b.down(result.x+20,result.y+10,t);b.up(t+19);t+=35;
        assert(!b.ui.waiting()); // stale result on the physical panel
        key(0);assert(b.ui.take(t).edits==1);b.publish(t);
        b.panel.idle=true;b.down(result.x+20,result.y+10,t);b.up(t+19);
        auto select=b.ui.take(t+150);assert(!select.edits && select.target.tap==(view==View::SetClock?Tap::Key:Tap::Result));
        b.hit.view=View::Menu;b.publish(t+160);b.ui.tick(t+200);
        assert(!b.ui.keyboard() && b.ui.take(t+201).kind==UiAction::None);
    }
    for(unsigned i=0;i<5;++i){
        Bench delay;delay.hit.view=View::Board;delay.publish();
        auto r=delayRect(i);delay.down(r.x+22,r.y+22,10);only(delay.page,delay.panel.pixels,r);
        delay.up(33);auto a=delay.ui.take(160);
        assert(a.target.tap==Tap::Delay && a.target.i==i && !a.edits);
    }
    Bench b;b.hit.view=View::Board;b.publish();
    b.down(26,660,10);b.up(20);b.down(26,660,35);b.down(88,660,45);b.up(55);
    assert(b.ui.take(57).edits==1); // a drag across keys cancels
    b.down(26,660,61);b.up(70);b.ui.touch(TouchReport::Home,{},71);
    assert(b.ui.leavingSearch() && !b.ui.takeEdits().edits);
    assert(b.ui.take(180).kind==UiAction::Home && !b.ui.waiting());
    std::cout<<"Keyboard: edits during stalled search, correction, overlapping repaints and stale rows passed.\n";
}
static void physical(){
    Bench b;b.ui.button(true,100);b.ui.button(true,165);only(b.page,b.panel.pixels,menuRow(0));
    b.ui.button(false,220);b.ui.button(false,285);only(b.page,b.panel.pixels,menuRow(1));
    auto s=b.ui.take(380);assert(s.kind==UiAction::S3 && s.target.i==1 && s.duration<Navigation::Hold);b.publish();
    b.ui.button(true,500);b.ui.button(true,570);b.ui.button(false,1250);b.ui.button(false,1320);
    s=b.ui.take(1410);assert(s.kind==UiAction::S3 && s.target.i==0 && s.duration>=Navigation::Hold);b.publish();b.ui.tick(1411);
    b.hit.view=View::Trains;b.hit.sheet=7;b.hit.rows=12;b.publish();b.down(88,320,1500);only(b.page,b.panel.pixels,trainRow(6));
    b.hit.edition++;assert(!b.ui.publish(b.page.data(),b.hit,1520));b.up(1550);assert(b.ui.take(1650).target.i==6);
    b.publish(1660);b.ui.tick(1661);b.down(88,320,1700);++b.hit.edition;assert(!b.ui.publish(b.page.data(),b.hit,1720));
    b.down(300,600,1740);b.up(1764);assert(!b.ui.waiting());b.publish(1770);assert(b.panel.pixels==b.page);
}
int main(int argc,char** argv){stalled(argc>1?argv[1]:"");timing();gestures();typing();physical();std::cout<<"Feedback timing, bounds, local focus, cancellation, panel clear and sleep checks passed.\n";}
