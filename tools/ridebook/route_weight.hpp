// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ridebook {
// A bounded correction to *existing* odds. No train IDs, geography,
// observation outcomes or reference labels are input to this model.
struct RouteWeight {
    enum Field {Age,Speed,Sigma,Delay,SecondGap,ThirdGap,Services,LegSeconds,ToCall,Fields};
    struct Features {int16_t x[Fields];};
    struct Stump {
        uint16_t field;
        int16_t split,left,right; // integer features, Q11 log-odds residuals
    };
    static_assert(sizeof(Stump)==8);
    static constexpr unsigned Limit=12;
    static constexpr int Units=2048;
    static int16_t feature(int64_t x){return int16_t(std::clamp<int64_t>(x,-32768,32767));}
    static float correction(const Features& f,const Stump* model,unsigned n){
        if(!model || n>Limit)return 0;
        int32_t sum=0;
        for(unsigned i=0;i<n;++i){
            auto& t=model[i];if(t.field>=Fields)return 0;
            sum+=f.x[t.field]<=t.split?t.left:t.right;
        }
        return std::clamp(sum,-Units,Units)/float(Units);
    }
    static float mass(float prior,float change){
        // Temper the relative likelihood, preserving structural zeros.
        float odds=prior*expf(change);
        return odds/((1-prior)+odds);
    }
};
}
