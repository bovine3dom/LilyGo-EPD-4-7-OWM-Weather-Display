// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "touch_ui.h"
#include <cstring>

namespace badge {
// This description belongs to the last complete frame. Input never consults a page under construction.
struct HitPage {
    View view=View::Sources;unsigned sheet=0,rows=0;uint32_t edition=0;Choice focus=Choice::Rail;
    bool extra=false,canDrag=false,manual=false,testing=false,canStart=false,canOff=false,allowSearch=true;
    Target at(Point p)const{
        if(testing)return TestStop.hit(p.x,p.y)?Target{Tap::TestStop}:Target{};
        if(canDrag && manual && Locate.hit(p.x,p.y))return {Tap::Follow};
        auto t=hit(view,p.x,p.y,sheet,rows,extra);
        if(t.tap==Tap::Find && !allowSearch)return {};
        if((t.tap==Tap::UsbRead || t.tap==Tap::UsbWrite) && !canStart)return {};
        if((t.tap==Tap::PowerOff && !canOff) || ((t.tap==Tap::TestAwake || t.tap==Tap::TestSleep) && !canStart))return {};
        return t;
    }
    HitRect border(Target t)const{
        switch(t.tap){
        case Tap::Row: return menuRow(t.i);
        case Tap::Train:return trainRow(t.i);
        case Tap::Connection:return ConnectionButton;
        case Tap::Density:return DensityButton;case Tap::Paths:return PathList;
        case Tap::Seek:return playbackKey(t.i);
        case Tap::Player:case Tap::CallPage:return callButton(t.i);
        case Tap::ReplayRide:case Tap::Calls:case Tap::Find:case Tap::Any:return Find;
        case Tap::Key:return keyRect(view,t.i);
        case Tap::Result:return resultRow(view,t.i);
        case Tap::Relation:return relationRect(t.i);
        case Tap::Delay:return delayRect(t.i);
        case Tap::Prev:return Prev;case Tap::Next:return Next;
        case Tap::Dim:return Less;case Tap::Bright:return More;
        case Tap::Menu:return mapView(view) || view==View::Sources?HitRect{}:Back;
        case Tap::Page:return {20,838,500,110};
        case Tap::Picker:return {0,extra?896:920,540,extra?56:32};
        case Tap::PhoneAuto:return AutoPhone;case Tap::PhoneFix:return FixPhone;
        case Tap::UsbRead:case Tap::PhoneLeft:case Tap::Keep:case Tap::TestAwake:case Tap::ResetOnly:return Keep;
        case Tap::UsbWrite:case Tap::PhoneRight:case Tap::Save:case Tap::PowerOff:case Tap::TestSleep:return SaveButton;
        case Tap::Follow:return Locate;case Tap::TestStop:return TestStop;default:return {};
        }
    }
    Target button(bool hold)const{
        if(testing)return {Tap::TestStop};
        if(menuView(view)){auto i=unsigned(hold?focus:nextChoice(view,focus));
            return i==unsigned(Choice::Dim)?Target{Tap::Dim}:i==unsigned(Choice::Bright)?Target{Tap::Bright}:Target{Tap::Row,i};}
        if(view==View::Evidence && hold)return {Tap::Density};
        if(view==View::Trains && rows){auto i=(sheet+!hold)%rows;return i/5==(sheet%rows)/5?Target{Tap::Train,i}:Target{Tap::Page,i};}
        if(view==View::UsbDrive)return hold && canStart?Target{Tap::UsbRead}:Target{Tap::Menu};
        if(view==View::Confirm)return hold?Target{Tap::Save}:Target{Tap::Menu};
        if(view==View::Power)return !hold?Target{Tap::Keep}:canOff?Target{Tap::PowerOff}:Target{};
        if(view==View::BatteryTest){auto i=(sheet+!hold)%3;return i==2 || !canStart?Target{Tap::Menu}:Target{i?Tap::TestSleep:Tap::TestAwake};}
        if((view==View::Trip && hold) || (view==View::History && !hold))return {Tap::Page};
        return {Tap::Menu};
    }
};
struct UiAction {
    enum Kind {None,Touch,Home,S3} kind=None;Target target{};uint32_t duration=0;View from=View::Sources;
    // Editing keys have fixed geometry across search results. The touch
    // task can collect a whole query while the application scans stations.
    uint8_t keys[48]{};unsigned edits=0;
};
struct UiTiming {uint32_t inputs=0,steps=0,pageMs=0;int32_t inkMs=-1;};
// Keep the first and latest samples of each finger configuration. A release always ends a stroke.
class StrokeQueue {
    static constexpr unsigned Cap=12;Contacts q[Cap]{};unsigned head=0,n=0;
    static bool same(const Contacts& a,const Contacts& b){return a.n==b.n && a.id[0]==b.id[0] && (a.n<2 || a.id[1]==b.id[1]);}
public:
    void push(Contacts c){
        if(n>=2 && c.n && same(c,q[(head+n-1)%Cap]) && same(c,q[(head+n-2)%Cap])){q[(head+n-1)%Cap]=c;return;}
        if(n==Cap){head=0;n=1;q[0]={};} // Rebase after input overrun, including a missed release.
        q[(head+n++)%Cap]=c;
    }
    bool pop(Contacts& c){if(!n)return false;c=q[head];head=(head+1)%Cap;--n;return true;}
};
inline bool sameRect(HitRect a,HitRect b){return a.x==b.x && a.y==b.y && a.w==b.w && a.h==b.h;}
inline void feedbackInk(uint8_t* buf,HitRect r,int phase){
    auto byte=[&](int x,int y)->uint8_t&{return buf[(539-x)*120+(y>>3)];};
    auto flip=[&](int x,int y){byte(x,y)^=128>>(y&7);};
    if(r.w==540 && r.x==0 && r.h>=16 && r.y>=0 && r.y+r.h<=952){
        // Brackets use the footer gutters. Keep the scale, the compass and both lines of type clear.
        for(int i=1;i<=3;++i)for(int y=r.y+2;y<r.y+r.h-2;++y){flip(i,y);flip(539-i,y);}
        for(int i=4;i<8;++i)for(int j=2;j<5;++j){flip(i,r.y+j);flip(539-i,r.y+j);flip(i,r.y+r.h-1-j);flip(539-i,r.y+r.h-1-j);}
    }else if(r.w>=16 && r.h>=16 && r.x>=0 && r.y>=0 && r.x+r.w<=540 && r.y+r.h<=952){
        // Inset the flash from the focus outline. Invert each pixel exactly once, also at the corners.
        for(int i=4;i<7;++i){int l=r.x+i,t=r.y+i,b=r.y+r.h-1-i,h=r.x+r.w-1-i;
            for(int x=l;x<=h;++x){flip(x,t);flip(x,b);}for(int y=t+1;y<b;++y){flip(l,y);flip(h,y);}}
    }
    if(phase<0)return;
    for(int x=Spinner.x;x<Spinner.x+Spinner.w;++x)for(int y=Spinner.y;y<Spinner.y+Spinner.h;++y)byte(x,y)&=~(128>>(y&7));
    constexpr int dx[]={0,5,7,5,0,-5,-7,-5},dy[]={-7,-5,0,5,7,5,0,-5};
    for(int j=0;j<8;++j){int k=(phase-j)&7,radius=j==0?2:j<=2?1:0;
        for(int i=-radius;i<=std::max(1,radius);++i)for(int h=-radius;h<=std::max(1,radius);++h){if(radius && i*i+h*h>radius*radius+1)continue;
            int x=Spinner.x+10+dx[k]+i,y=Spinner.y+10+dy[k]+h;byte(x,y)|=128>>(y&7);}}
}
// All methods run under one short UI mutex. Only publish() reads an application frame; the caller
// owns it until that copy completes. The painter takes its own copy of each submitted target.
template<class Panel> class PageFeedback {
    enum Mode {Quiet,Auto,Queued,Loading,Finishing,Editing};Mode mode=Quiet;Panel& panel;uint8_t *clean,*scratch;
    HitPage page{};UiAction action{};HitRect rim{};int phase=-1;uint32_t since=0,last=0;
    UiTiming counts{};bool measure=false,visible=false,seen=false,muted=false,clearing=false,drag=false,swallow=false;
    bool raw=false,down=false,armed=false;uint32_t stable=0,buttonAt=0;
    Point origin{};uint8_t finger=0;TapGesture gesture;StrokeQueue strokes;
    void send(){if(muted || clearing)return;
        if(!rim.w && phase<0){panel.paintLater(clean);return;}
        std::memcpy(scratch,clean,Bytes);feedbackInk(scratch,rim,phase);panel.paintLater(scratch);
    }
    void outline(HitRect r){if(!sameRect(rim,r)){rim=r;send();}}
    bool accepts()const{return visible && (mode==Quiet || mode==Auto || (mode==Finishing && panel.isIdle()));}
    bool editable(Target t)const{
        return keyboard() && t.tap==Tap::Key && !(page.view==View::SetClock && t.i==11) &&
               mode!=Queued && mode!=Loading;
    }
    void append(Target t,uint32_t now){
        if(mode!=Editing){mode=Editing;action={UiAction::Touch,t,0,page.view};phase=-1;}
        if(action.edits==sizeof(action.keys))return;
        if(!action.edits){since=now;measure=true;}
        action.keys[action.edits++]=uint8_t(t.i);++counts.inputs;
        // The down stroke has already flashed the border. Deliver the key
        // immediately, even while the preceding page is still settling.
        last=now;seen=true;
    }
    void endStroke(){if(drag)strokes.push({});drag=false;}
    void loseContact(){swallow|=gesture.pressed();gesture={};endStroke();armed=false;}
    void accept(UiAction a,uint32_t now,bool local=false){
        if(!accepts())return;
        mode=Queued;a.from=page.view;action=a;since=last=now;seen=false;measure=true;++counts.inputs;counts.inkMs=-1;
        rim=page.border(a.target);phase=local && rim.w?-1:0;send();
    }
public:
    static constexpr size_t Bytes=960*540/8;static constexpr uint32_t FlashMs=90,StepMs=200;
    PageFeedback(Panel& p,uint8_t* c,uint8_t* s):panel(p),clean(c),scratch(s){std::memset(clean,0,Bytes);}
    UiTiming timing()const{return counts;}
    bool keyboard()const{return visible && !page.testing &&
        (page.view==View::Board || page.view==View::Alight || page.view==View::SetClock);}
    bool waiting()const{return mode==Queued || (mode==Editing && action.edits);}
    bool occupied()const{return gesture.pressed() || raw || down || waiting();}
    bool maintenanceOK()const{return !occupied() && mode==Quiet && !muted;}
    bool settled(uint8_t* dst,View view)const{
        if(!visible || page.view!=view || !maintenanceOK() || clearing || !panel.isIdle())return false;
        std::memcpy(dst,clean,Bytes);return true;
    }
    void beginClear(){clearing=true;}
    void endClear(){clearing=false;send();} // The waveform reset the driver's pending target. Replay the latest ink.
    void mute(bool v){muted=v;}
    void seed(const uint8_t* f){std::memcpy(clean,f,Bytes);}
    void reset(){mode=Quiet;action={};rim={};phase=-1;measure=visible=false;gesture={};strokes={};drag=swallow=raw=down=armed=false;}
    void load(uint32_t now,bool user){
        if(mode==Queued || mode==Loading || mode==Editing)return;
        if(user){loseContact();strokes={};rim={};mode=Loading;since=last=now;phase=0;send();}
        else if(mode==Quiet || mode==Finishing){mode=Auto;since=last=now;}
    }
    bool publish(const uint8_t* f,const HitPage& p,uint32_t now){
        if(waiting())return false; // An earlier job finished underneath an accepted touch.
        bool newList=p.view==View::Trains && page.view==p.view && (p.edition!=page.edition || p.sheet!=page.sheet);
        if(newList && (gesture.candidate().tap==Tap::Train || (armed && down)))return false; // Keep the train under the finger.
        bool layout=p.view!=page.view || p.testing!=page.testing || newList;
        if(layout || (gesture.pressed() && !(p.at(origin)==page.at(origin))))loseContact();
        if(measure){counts.pageMs=now-since;measure=false;}
        bool landing=mode==Finishing && !layout;
        page=p;visible=true;rim=page.border(armed && down?page.button(true):gesture.candidate());
        std::memcpy(clean,f,Bytes);
        if(phase>=0 && !p.testing && !muted){mode=Finishing;if(!landing)send();}
        else{mode=Quiet;phase=-1;send();}
        return true;
    }
    void tick(uint32_t now){
        if(mode==Quiet || clearing || muted)return;
        bool idle=panel.isIdle();
        if(mode==Finishing){if(idle){mode=Quiet;phase=-1;send();}return;}
        if(waiting() && !seen){if(!idle)return;seen=true;counts.inkMs=now-since;}
        if(now-last<StepMs || !idle)return;
        last=now;++counts.steps;phase=(phase+1)&7;if(mode!=Auto)rim={};send();
    }
    bool leavingSearch()const{
        return mode==Queued && (action.kind==UiAction::Home || action.target.tap==Tap::Menu);
    }
    UiAction takeEdits(){
        if(mode!=Editing || !action.edits)return {};
        auto batch=action;action.edits=0;return batch;
    }
    UiAction take(uint32_t now){
        if(mode==Editing)return takeEdits();
        tick(now);if(mode!=Queued || clearing || (!muted && (!seen || now-since<FlashMs)))return {};
        mode=Loading;return action;
    }
    bool motion(Contacts& c){return strokes.pop(c);}
    void touch(TouchReport::Event e,const Contacts& c,uint32_t now){
        if(e==TouchReport::None)return;
        if(e==TouchReport::Home){
            loseContact();
            if(mode==Editing){mode=Quiet;action={};}
            accept({UiAction::Home},now);return;
        }
        if(e==TouchReport::Cancel){if(gesture.pressed()){loseContact();outline({});}return;}
        if(e==TouchReport::Up){auto t=gesture.release();endStroke();swallow=false;
            if(editable(t))append(t,now);
            else if(t.tap!=Tap::None)accept({UiAction::Touch,t},now,t.tap==Tap::Dim || t.tap==Tap::Bright);
            else if(accepts() && !down)outline({});
            return;}
        Point p=c.p[0];auto t=page.at(p);
        // Only the fixed keys can cross a keyboard repaint. A result row
        // can refer to a different station after the next search.
        bool settling=keyboard() && !gesture.pressed() && !panel.isIdle();
        if((!gesture.pressed() && (!accepts() || settling) && !editable(t)) || down || swallow){swallow=true;return;}
        if(!gesture.pressed()){origin=p;finger=c.id[0];drag=page.canDrag && t.tap==Tap::Menu && (c.n==1 || c.p[1].y<(page.extra?896:920));}
        gesture.contact(p,t,c.n==1 && c.id[0]==finger);
        if(drag){strokes.push(c);int dx=p.x-origin.x,dy=p.y-origin.y;if(dx*dx+dy*dy>=49)gesture.cancel();}
        outline(page.border(gesture.candidate()));
    }
    void button(bool level,uint32_t now){
        if(raw!=level){raw=level;stable=now;}
        if(raw==down || now-stable<65)return;
        down=raw;
        if(down){armed=accepts() && !gesture.pressed();buttonAt=now;if(armed)outline(page.border(page.button(true)));return;}
        if(armed){bool hold=now-buttonAt>=Navigation::Hold;auto t=page.button(hold);
            if(t.tap!=Tap::None)accept({UiAction::S3,t,now-buttonAt},now,page.view==View::Menu && (!hold || t.tap==Tap::Dim || t.tap==Tap::Bright));
            else outline({});}armed=false;
    }
};
}
