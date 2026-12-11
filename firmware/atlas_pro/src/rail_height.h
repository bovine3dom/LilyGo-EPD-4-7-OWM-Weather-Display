// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "../../../tools/ridebook/device_schedule.hpp"
namespace badge {
// Each line has knots at multiples of step metres. The high bit starts a new supported interval.
class RailHeight {
    const uint8_t *offsets=nullptr,*rows=nullptr;unsigned n=0,step=0;
    unsigned knot(unsigned i)const{return ridebook::u16(rows+4*i);}
    float z(unsigned i)const{return int16_t(ridebook::u16(rows+4*i+2));}
public:
    bool open(const uint8_t* b,size_t bytes,uint32_t bookCrc,unsigned lines){
        *this={};if(!b || bytes<20 || memcmp(b,"RZ01",4) || ridebook::u32(b+4)!=ridebook::record_crc(b+8,bytes-8) ||
            ridebook::u32(b+8)!=bookCrc || !lines || lines>128 || ridebook::u16(b+12)!=lines)return false;
        unsigned pitch=ridebook::u16(b+14),head=16+2*(lines+1);if(pitch!=128 || bytes<head || (bytes-head)%4)return false;
        auto idx=b+16,p=b+head;size_t count=(bytes-head)/4;
        if(ridebook::u16(idx) || ridebook::u16(idx+2*lines)!=count)return false;
        for(unsigned i=0;i<lines;++i){
            unsigned lo=ridebook::u16(idx+2*i),hi=ridebook::u16(idx+2*i+2);
            if(hi>count || lo>hi || (lo!=hi && !(ridebook::u16(p+4*lo)&0x8000)))return false;
            for(unsigned k=lo;k<hi;++k){
                int h=int16_t(ridebook::u16(p+4*k+2));
                if(h< -500 || h>7000 || (k>lo && (ridebook::u16(p+4*k)&32767)<=(ridebook::u16(p+4*k-4)&32767)))return false;
            }
        }
        n=lines;step=pitch;offsets=idx;rows=p;return true;
    }
    float at(int line,float metres)const{
        if(unsigned(line)>=n || !(metres>=0) || !std::isfinite(metres))return NAN;
        auto lo=ridebook::u16(offsets+2*line),hi=ridebook::u16(offsets+2*line+2);
        unsigned l=lo,r=hi;float s=metres/step;
        while(l<r){unsigned m=(l+r)/2;if((knot(m)&32767)<=s)l=m+1;else r=m;}
        if(l==lo)return NAN;
        unsigned a=knot(l-1)&32767;if(s==a)return z(l-1);
        if(l==hi || (knot(l)&32768))return NAN;
        return z(l-1)+(z(l)-z(l-1))*((s-a)/((knot(l)&32767)-a));
    }
};
}
