// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book.h"
#include "../../../tools/ridebook/device_schedule.hpp"
#include <optional>
namespace badge {
// Private timetable, history and service date. A bench run never changes the rider's train.
struct TrialSchedule {
    std::optional<ridebook::Timetable> table;ridebook::Trail trail{};unsigned last=UINT32_MAX;uint32_t rankStamp=0;
    void stop(){table.reset();}
    bool start(const uint8_t* src,size_t size){table.emplace();trail={};last=UINT32_MAX;return table->load(src,size);}
    int lookup(const Book& book,uint32_t age){
        if(!table || age/1000==last)return -1;
        last=age/1000;Location l;auto p=book.replay(float(last),l);
        ridebook::Position at{1796857200u+36000+last,l.s,l.dir}; // 10 December 2026, 10:00 on the service clock
        trail.sample(at,p.v*3.6f,table->anchors,table->stations);
        auto hits=table->match({},trail,at);
        rankStamp=hits.total^(hits.n?uint32_t(hits.items[0].rank)*31u+uint32_t(hits.items[0].key.run)*17u:0u);
        return int(hits.examined);
    }
};
}
