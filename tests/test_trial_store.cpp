// SPDX-License-Identifier: GPL-3.0-only
// Invoke "seed DIR", then "restart DIR" as separate host processes.
#include "../firmware/atlas_pro/src/trial_store.h"
#include <cassert>
#include <iostream>
using namespace badge::trial;
int main(int argc,char** argv){
    assert(argc==3);nvtest::dir=argv[2];Nvs n;assert(n.room());
    nvtest::freeEntries=250;assert(!n.room());nvtest::owned=230;assert(n.room());
    Head h;Result r;Stage p;Last summary;Nap nap;SleepResult sleep;
    if(std::string(argv[1])=="seed"){
        assert(!n.get("head",h));h.id=73;assert(n.put("head",h));
        r.tag=RunTag;r.id=50;for(auto& x:r.rows){x.ms=35000;x.uwMs=uint64_t(x.ms)*500000;}
        assert(n.put("last",Last::from(r)));p.id=h.id;p.index=0;p.sealed=1;p.record(r.rows[0]);
        assert(n.put("p00",p));p={};p.id=h.id;p.index=1;p.add(5000,{5000,4100,-133,{123,0,0,0,0}});p.add(10000,{10000,4088,-128,{}});
        assert(n.put("p01",p));nap.id=81;nap.boot=251;nap.before=984;nap.latest=983;nap.ms=600023;assert(n.put("napstart",nap));
        nvtest::failCommit=true;p.record(r.rows[1]);p.sealed=1;assert(!n.put("p01",p));
        return 0;
    }
    assert(std::string(argv[1])=="restart");assert(n.get("head",h) && h.id==73 && !h.closed);
    assert(recover(n,h,r)==1 && r.mean(Park,1)==500);
    assert(n.get("p01",p) && !p.sealed && p.n==2 && p.raw[1].ma()==-128 && p.raw[0].frames()==123);
    assert(n.get("last",summary) && summary.id==50);summary.expand(r);assert(r.valid() && r.mean(Near10)==500);
    assert(n.get("napstart",nap) && nap.ms==600023 && nap.latest==983 && !n.get("sleep",sleep));
    p={};p.id=h.id;p.index=1;p.sealed=1;p.record(r.rows[1]);assert(n.put("p01",p) && recover(n,h,r)==2);
    std::filesystem::resize_file(nvtest::dir/"p01",19);assert(!n.get("p01",p) && recover(n,h,r)==1);
    std::cout<<"Storage adapter: separate-process recovery, previous summary, raw samples, interrupted sleep, failed commit and short blob passed.\n";
}
