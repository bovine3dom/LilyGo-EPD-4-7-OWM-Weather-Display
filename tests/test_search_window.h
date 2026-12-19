// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../firmware/atlas_pro/src/assist_window.h"
static void searchWindow(const CardPassage& path,const MapEstimate& e,uint32_t now){
    using namespace badge::phone;
    SearchWindow w;Decision d;d.action=Decision::Search;d.gps=100;
    unsigned reviews=0;
    auto price=[&](){++reviews;return SearchWindow::Offer{90000,42};};
    uint32_t t=UINT32_MAX-40000;
    assert(w.review(d,t,10,5,true,price).wait==90000);
    assert(w.review(d,t+40000,10,5,true,price).wait==50000);
    assert(!w.review(d,t+90000,10,5,true,price).wait && reviews==1);
    // Changed evidence, a new generation and Endurance all release the hold.
    for(int cause=0;cause<4;++cause){
        d.surprise=0;
        assert(w.review(d,t,10,5,true,price).wait==90000);
        if(cause==3)d.surprise=.3f;
        assert(!w.review(d,t+1,10+(cause==0),5+(cause==1),cause!=2,price).wait);
    }
    d.action=Decision::Check;
    assert(!w.review(d,t,10,5,true,price).wait && reviews==5);
    Opportunity together,split,release,portal;
    for(unsigned i=0;i<2;++i){
        together.add({{0,0},.5f,i,true},0,1,20);
        split.add({{float(i)*400,0},.5f,i,false},0,1,20);
        release.add({{float(i)*400,0},.5f,0,!i},0,1,20);
        portal.add({{0,0},.5f,i,true},.9f,1,20);
    }
    d.surprise=0;
    assert(w.gain(together,together,d,30)<0 && w.gain(together,split,d,30)>0);
    assert(w.gain(together,release,d,30)>0 && w.gain(portal,together,d,30)>0);
    assert(w.gain(together,portal,d,30)<0);
    auto rev=path.revision();Opportunity sample;
    assert(sample.project(path,e,now,90000,20) && sample.n==sample.Samples*e.density()->n);
    assert(rev==path.revision());
    for(unsigned i=0;i<path.branches();++i){
        auto& b=path.branch(i);
        assert(b.fusion.current(b.tt,b.trip,b.anchor,now));
    }
}
