// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "fast_atlas.h"

namespace badge::card {
// Each bit covers 90 minutes on every service date. A bit can admit
// unrelated events. Only an empty intersection can exclude a page.
class MotionHours {
    const uint8_t* masks=nullptr;
    uint16_t wanted=0;
public:
    static constexpr unsigned Events=(4096-16)/16;
#if defined(H752_SEARCH_BENCH) || defined(H752_READ_TRACE)
    inline static bool enabled=true;
    inline static unsigned skipped=0;
#endif
    MotionHours(const ObjectRef& ref,unsigned rows){
#if defined(H752_SEARCH_BENCH) || defined(H752_READ_TRACE)
        if(!enabled)return;
#endif
        auto file=quickLayer("MH01",ref);
        if(file.len!=8+2*((uint64_t(rows)+Events-1)/Events) || sd::le32(file.p)!=rows ||
           sd::crc32(file.p,file.len-4)!=sd::le32(file.p+file.len-4))return;
        masks=file.p+4;
    }
    void include(int t,int early,int late,unsigned last){
        int64_t lo=std::max<int64_t>(0,int64_t(t)-late),hi=std::min<int64_t>(last,int64_t(t)+early);
        if(lo>hi)return;
        unsigned first=lo/5400,n=std::min<int64_t>(16,hi/5400-first+1);
        uint32_t bits=((1u<<n)-1)<<(first%16);
        wanted|=uint16_t(bits | (bits>>16));
    }
    bool skip(unsigned row)const{
        if(!masks || (wanted & sd::le16(masks+2*(row/Events))))return false;
#if defined(H752_SEARCH_BENCH) || defined(H752_READ_TRACE)
        ++skipped;
#endif
        return true;
    }
};
}
