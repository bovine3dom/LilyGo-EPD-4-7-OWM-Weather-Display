// SPDX-License-Identifier: GPL-3.0-only
#include "../firmware/atlas_pro/src/trip_strip.h"
#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>
using namespace ridebook;
static void underground(){
    uint8_t bytes[]={0,0,0,0,0,0, 1,0,100,0,100,0, 2,0,200,0,200,0};
    Anchor stops[]={{1,0,0,0},{2,2000,0,0},{3,4000,0,0}};
    RunPlan q{bytes,stops,3,20000,36000};
    TunnelAnchor a{{20050,1000,1,0},1000,0,0,20};
    auto at=[&](unsigned sec){return forecast(q,a,1000+1000*sec);};
    auto m=at(10);assert(m.ok && m.next==1 && m.chain>1199 && m.chain<1201 && !m.delay);
    m=at(49);assert(!m.platform && m.chain<2000);m=at(50);assert(m.platform && m.chain==2000 && m.next==2 && m.delay==60);
    assert(at(109).platform && at(111).chain>2000);assert(at(210).platform && at(4000).chain==4000);
    bytes[10]=190;m=at(135);assert(m.platform && m.delay==0);assert(!at(141).platform);
    bytes[10]=100;bytes[7]=2;assert(!at(51).platform && at(51).next==2 && !at(51).delay);bytes[7]=0;
    a={{20135,2000,1,0},1000,2,35,0};assert(at(24).platform && !at(26).platform && at(1).delay==60);
    a.station=0;a.fix.chain=1600;assert(!at(50).ok);a.mps=20;a.fix.dir=-1;assert(!at(50).ok);
    for(auto& s:stops)s.chain=4000-s.chain;
    a={{20050,3000,-1,0},1000,0,0,20};assert(at(10).chain==2800 && at(50).platform);
    q.typical=true;assert(!at(10).ok);q.typical=false;a.fix.utc=0;assert(!at(10).ok);
}
int main(int argc,char** argv){
    assert(argc==2);std::ifstream f(argv[1],std::ios::binary);std::vector<uint8_t> b{std::istreambuf_iterator<char>(f),{}};
    Timetable tt;assert(tt.load(b.data(),b.size()));assert(!tt.covers(tt.first-1) && tt.published(tt.until-1) && tt.typical(tt.until));
    auto spring=swissLaterKey(20270328),fall=swissLaterKey(20271031);
    assert(spring.start-swissLaterKey(20270327).start==82800 && fall.start-swissLaterKey(20271030).start==90000);
    assert(!swissLaterKey(20320231).key && swissLaterKey(20320229).key && !swissLaterKey(20300229).key);
    for(uint32_t date:{20261210u,20270204u,20271028u,20271211u,20320205u,20320812u}){
        auto day=swissLaterKey(date);bool later=date>20271211;unsigned count=0;int sample=-1;RunPlan q;
        for(int i=0;*tt.label(i);++i){auto p=tt.plan({i,date});if(!p.n)continue;assert(p.typical==later);
            ++count;if(p.n>=3 && !p.flags(0) && !p.flags(1) && std::abs(p.stop(1).chain-p.stop(0).chain)>2000){q=p;sample=i;}}
        assert(count>80 && sample>=0);
        auto utc=uint32_t((q.dep(0)+q.arr(1))/2);
        Position pos{utc,.5f*(q.stop(0).chain+q.stop(1).chain),q.stop(1).chain>q.stop(0).chain?1:-1};
        auto list=tt.match({},{},pos,{}, {},{sample,date});assert(list.total && list.includes && tt.covers(utc));
        RideSession s;s.started=true;s.position=s.compared=pos;s.lastUtc=utc;s.selected={sample,date};
        badge::TripStrip strip;char text[66];strip.format(text,s,tt,0);assert(bool(std::strstr(text,"Usual:"))==later);
        std::cout<<date<<" ("<<count<<" active, "<<list.total<<" fitting) "<<text<<"\n";
        assert(day.key==date);
    }
    b.back()^=1;assert(!tt.load(b.data(),b.size()));underground();std::cout<<"Published dates, usual weekdays, DST and tunnel dwell passed\n";
}
