// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cstdint>
namespace badge {
// Call on a changed target only. A map index or distinct card identifies a page.
// A button focus change, marker move or instrument edit stays on the same page.
class RefreshBudget {
    uint32_t cleared=0,previous=0,active=0;unsigned pages=0;int last=-9999;bool seen=false;
public:
    static constexpr uint32_t Minimum=600000,SamePage=1200000;
    void reset(uint32_t now){cleared=previous=now;active=pages=0;last=-9999;seen=false;}
    bool due(uint32_t now,int target){
        bool page=target!=last;if(page){pages=std::min(12u,pages+1);last=target;}
        if(seen)active=std::min(SamePage,active+std::min<uint32_t>(1500,now-previous));
        seen=true;previous=now;
        return now-cleared>=Minimum && ((page && pages>=12) || active>=SamePage);
    }
};
}
