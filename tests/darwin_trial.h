// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace timing_trial {
static ridebook::DarwinTable arrivals,passes;
struct Arm {const char* name;ridebook::DarwinPrior model;};
static const Arm arms[]={
    {"field",{}},
    {"arrival",{&arrivals,&passes,.35f,0}},
    {"passing",{&arrivals,&passes,.35f,1}},
    {"darwin",{&arrivals,&passes,.35f,.35f}},
    {"gentle",{&arrivals,&passes,.10f,.35f}},
    {"no-trend",{&arrivals,&passes,.35f,.35f,false}},
    {"relative",{&arrivals,&passes,.35f,.35f,true,ridebook::DarwinPrior::Relative}},
    {"increment",{&arrivals,&passes,.35f,.35f,true,ridebook::DarwinPrior::Increment}},
    {"neutral",{&arrivals,&passes,0,.35f}},
};
static void load(const std::string& dir){
    auto a=data(dir+"/arrival-1.dp01"),p=data(dir+"/pass-1.dp01");
    assert(arrivals.load(a.data(),a.size(),ridebook::DarwinTable::Arrival));
    assert(passes.load(p.data(),p.size(),ridebook::DarwinTable::Pass));
}
}
