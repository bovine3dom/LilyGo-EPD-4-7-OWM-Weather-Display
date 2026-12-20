// SPDX-License-Identifier: GPL-3.0-only
// Exercise a corruption or a failed read at every page of a successful leg.
#include "../tools/ridebook/route_card.hpp"
#include <cassert>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>
using namespace ridebook::sd;
int main(int argc,char** argv){
    assert(argc==4);
    std::ifstream f(argv[1],std::ios::binary);
    std::vector<uint8_t> file{std::istreambuf_iterator<char>(f),{}};
    uint8_t ed[32],sh[32];
    for(unsigned i=0;i<32;++i){
        ed[i]=std::stoul(std::string(argv[2]).substr(2*i,2),nullptr,16);
        sh[i]=std::stoul(std::string(argv[3]).substr(2*i,2),nullptr,16);
    }
    std::set<uint32_t> log;
    int64_t fault=-1;unsigned mode=0;
    auto read=[&](uint32_t pg,uint8_t* dst){
        log.insert(pg);
        if(pg==fault && !mode)return false;
        size_t src=(pg==fault && mode==2?0:pg)*size_t(4096);
        if(src+4096>file.size())return false;
        std::memcpy(dst,file.data()+src,4096);
        if(pg==fault && mode==1)dst[41]^=128;
        return true;
    };
    RouteCard card,other;CurveLeg leg;CurvePosition p;uint8_t flags=0;
    Run run{100,1,0,0,4,0};
    auto start=[&](){return card.open(read,file.size(),ed,sh);};
    auto query=[&](){
        auto s=card.leg(read,run,0,leg,flags);
        if(s!=PathStatus::Ok)return s;
        return card.position(read,leg,leg.lengthCm()/2,p);
    };
    assert(!card.open(read,file.size()-1,ed,sh));
    ed[0]^=1;assert(!start());ed[0]^=1;sh[31]^=4;assert(!start());sh[31]^=4;
    log.clear();assert(start() && query()==PathStatus::Ok && !flags && leg.lengthCm()==40000);
    auto needed=log;assert(needed.size()>=6);
    auto reads=card.reads;
    assert(card.position(read,leg,20000,p)==PathStatus::Ok && card.reads==reads);
    assert(card.position(read,leg,40001,p)==PathStatus::OutsideLeg && !p.latE6 && !p.lonE6);
    LocatedFix fix;
    assert(card.locateFix(read,leg,{47002000,8000000},0,40000,40,fix)==FixStatus::Ok && fix.progressCm==20000);
    auto unknown=[](uint32_t cm,unsigned speed,unsigned cover){assert(cm==40000 && !speed && !cover);};
    assert(!card.annotated() && card.profile(read,leg,unknown));
    assert(card.locateFix(read,leg,{47020000,8000000},0,40000,40,fix)==FixStatus::NoMatch && !fix.progressCm);
    assert(card.locateFix(read,leg,{47002000,8000000},21000,40000,40,fix)==FixStatus::AtWindowEdge && !fix.progressCm);
    assert(card.locateFix(read,leg,{47002000,8000000},20000,50000,40,fix)==FixStatus::Invalid);
    CurveVertex retained[64];auto cached=leg;
    assert(card.retain(read,cached,retained));
    auto offline=[](uint32_t,uint8_t*){assert(false && "I/O on a retained leg");return false;};
    assert(card.locateFix(offline,cached,{47002000,8000000},0,40000,40,fix)==FixStatus::Ok && fix.progressCm==20000);
    for(unsigned at=0;at<=40000;at+=200){
        CurvePosition original,buffered;
        assert(card.position(read,leg,at,original)==PathStatus::Ok);
        assert(card.position(offline,cached,at,buffered)==PathStatus::Ok);
        assert(original.latE6==buffered.latE6 && original.lonE6==buffered.lonE6);
    }
    assert(other.open(read,file.size(),ed,sh));
    assert(other.position(read,leg,20000,p)==PathStatus::Invalid && !p.latE6 && !p.lonE6);
    assert(!other.profile(read,leg,unknown));
    card.remove();
    assert(card.position(offline,cached,0,p)==PathStatus::Invalid);
    assert(card.position(read,leg,20000,p)==PathStatus::Invalid && !p.latE6 && !p.lonE6);
    assert(!card.profile(read,leg,unknown));
    assert(card.locateFix(read,leg,{47002000,8000000},0,40000,40,fix)==FixStatus::Invalid);
    assert(start() && card.position(read,leg,0,p)==PathStatus::Invalid);
    assert(card.leg(read,run,3,leg,flags)==PathStatus::OutsideLeg);
    Run wrong=run;wrong.service=99;assert(card.leg(read,wrong,0,leg,flags)==PathStatus::Missing);
    wrong=run;wrong.section=1;assert(card.leg(read,wrong,0,leg,flags)==PathStatus::Missing);
    for(auto pg:needed)for(mode=0;mode<3;++mode){
        if(!pg && mode==2)continue;
        fault=pg;if(!pg)assert(!start());else assert(start() && query()==PathStatus::Invalid);
    }
    fault=-1;assert(start() && query()==PathStatus::Ok);
    // Compare the sequential cursor with a fresh binary search, including
    // a section boundary, a backward seek and a different vehicle.
    unsigned step=0;
    for(unsigned i:{1u,2u,0u,2u,1u,0u,1u}){
        auto r=run;if(++step==7)++r.vehicle;
        CurveLeg reference;uint8_t flags2;
        assert(other.open(read,file.size(),ed,sh));
        auto status=other.leg(read,r,i,reference,flags2);
        assert(card.leg(read,r,i,leg,flags)==status && flags==flags2);
        if(status!=PathStatus::Ok)continue;
        assert(leg.lengthCm()==reference.lengthCm());
        CurvePosition q{};
        assert(card.position(read,leg,0,p)==other.position(read,reference,0,q));
        assert(p.latE6==q.latE6 && p.lonE6==q.lonE6);
    }
}
