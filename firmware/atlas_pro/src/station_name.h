// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <climits>
#include <cstring>
#include "../../../tools/ridebook/ride_session.hpp"

namespace badge::boarding {
// The station names use Latin-1. The keyboard supplies plain, lower-case searches.
// Preserve the station rank inside a match class. An exact Giswil search
// must put it ahead of a more frequent Hergiswil service.
inline unsigned matchClass(const char* name,const char* query){
    if(!*query)return 1;
    unsigned best=0;
    for(bool spaces:{false,true}){
        char folded[66];
        unsigned out=0;
        for(const unsigned char* s=(const unsigned char*)name;*s && out<63;++s){
            unsigned c=*s;
            if(c>=192){const char* latin="aaaaaaaceeeeiiiidnoooooxouuuuypsaaaaaaaceeeeiiiidnoooooxouuuuypy";
                if(c==223)folded[out++]='s';
                c=latin[c-192];}
            if(c>='A' && c<='Z')c+='a'-'A';
            if((c>='a' && c<='z') || (c>='0' && c<='9') || c==' ')folded[out++]=char(c);
            else if(spaces)folded[out++]=' ';
        }
        folded[out]=0;
        if(!std::strcmp(folded,query))return 3;
        if(auto at=std::strstr(folded,query))best=std::max(best,at==folded?2u:1u);
    }
    return best;
}

// Here permits waiting for a future train. Previous and Next describe
// the same interval between consecutive passenger calls.
inline ridebook::DelayBand boardingWindow(unsigned button,uint32_t now,bool here,int64_t start,int64_t until){
    if(!here && until<=start)return {};
    return ridebook::DelayBand::choose(button,int(now-until),here?INT_MAX:int(now-start)+1);
}
}
