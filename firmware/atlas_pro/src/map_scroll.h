// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "map_camera.h"

namespace badge {
// Keep the sheet that was under the finger. Translate it by packed bytes. The field
// renderer supplies newly exposed ground. Labels stay upright on a rotated final sheet.
struct ScrollSheet {
    uint8_t* saved=nullptr;Page page{};int rows=0;bool locator=false;
    void forget(){rows=0;}
    void capture(const uint8_t* from,Page p,int height,bool hadLocator){
        if(rows || !from)return;
        if(!saved)saved=static_cast<uint8_t*>(ps_malloc(field::Plane));
        if(saved){memcpy(saved,from,field::Plane);page=p;rows=height;locator=hadLocator;}
    }
    bool translate(uint8_t* to,const Page& camera,int height)const{
        if(!saved || !rows || fabsf(camera.scale-page.scale)>1e-5f || fabsf(camera.ux-page.ux)>1e-5f || fabsf(camera.uy-page.uy)>1e-5f)return false;
        auto mid=page.pixel({float(camera.x),float(camera.y)});
        int dx=int(lroundf(mid.x-270)),dy=int(lroundf(mid.y-MapRows*.5f));
        int lo=std::max(0,-dx),hi=std::min(540,540-dx);
        if(hi<=lo || dy>=rows || dy<=-height)return false;
        for(int x=lo;x<hi;++x){int sx=x+dx;
            int top=sx<129?32:0; // source flag
            if(locator && sx>=Locate.x && sx<Locate.x+Locate.w)top=Locate.y+Locate.h;
            int start=std::max(0,top-dy),end=std::min(height,rows-dy);
            if(x>=Locate.x && x<Locate.x+Locate.w)start=std::max(start,Locate.y+Locate.h);
            // Leave up to seven edge pixels from the newly rendered map.
            int b=(start+7)/8,limit=end/8;if(b>=limit)continue;
            auto d=to+(539-x)*field::Stride+b;auto s=saved+(539-sx)*field::Stride+(b*8+dy)/8;int shift=(b*8+dy)%8;
            if(!shift)memcpy(d,s,limit-b);
            else for(;b<limit;++b,++s)*d++=uint8_t(unsigned(s[0])<<shift | unsigned(s[1])>>(8-shift));
        }
        return true;
    }
};
}
