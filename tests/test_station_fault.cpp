// SPDX-License-Identifier: GPL-3.0-only
// Test a failed read at every page of a successful (possibly multi-stage) lookup.
#include "../tools/ridebook/station_search.hpp"
#include <cassert>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <set>
using namespace ridebook::sd;
int main(int argc, char **argv) {
    assert(argc == 3);
    std::ifstream f(argv[1], std::ios::binary);
    std::vector<uint8_t> file{std::istreambuf_iterator<char>(f), {}};
    uint8_t ed[32];
    for (unsigned i = 0; i < 32; ++i)
        ed[i] = std::stoul(std::string(argv[2]).substr(2 * i, 2), nullptr, 16);
    std::set<uint32_t> log;
    int64_t fault = -1;
    bool corrupt = false;
    auto read = [&](uint32_t pg, uint8_t *out) {
        log.insert(pg);
        size_t pos = size_t(pg) * 4096;
        if (pos + 4096 > file.size() || (pg == fault && !corrupt))
            return false;
        std::memcpy(out, file.data() + pos, 4096);
        if (pg == fault)
            out[123] ^= 32;
        return true;
    };
    StationCard c;
    StationSearch q;
    Answer a;
    ed[0] ^= 1;
    assert(!c.open(read, file.size(), ed));
    ed[0] ^= 1;
    assert(!c.open(read, file.size() - 1, ed));
    log.clear();
    Observation obs[] = {{4700000, 800000, 1796897040, Event::Arrival},
                         {4701000, 802000, 1796898180, Event::Arrival}};
    auto run = [&] { return q.query(c, read, obs, 2, 200, 120, 600, a); };
    assert(c.open(read, file.size(), ed) && run() == Status::Ok && a.total == 1);
    Detail detail;
    auto searchPages = log;
    assert(describe(c, read, a.best[0], detail) && detail.hasNext);
    auto trace = log;
    assert(trace.size() > searchPages.size());
    for (auto pg : trace)
        for (bool flip : {false, true}) {
            fault = pg;
            corrupt = flip;
            if (!pg) {
                assert(!c.open(read, file.size(), ed));
                continue;
            }
            assert(c.open(read, file.size(), ed));
            a.total = 900;
            if (searchPages.count(pg)) {
                assert(run() == Status::Invalid && !a.total && !a.shown);
            } else {
                assert(run() == Status::Ok && a.total == 1);
                detail.hasNext = true;
                assert(!describe(c, read, a.best[0], detail) && !detail.hasNext && !detail.label[0]);
            }
        }
    fault = -1;
    assert(c.open(read, file.size(), ed) && run() == Status::Ok && a.total == 1);
    // CRC from another region/edition fails even when the page position and table match.
    file[8] ^= 1;
    ed[0] ^= 1;
    uint32_t seed = crc32(file.data(), 4092);
    for (unsigned i = 0; i < 4; ++i)
        file[4092 + i] = uint8_t(seed >> (8 * i));
    assert(c.open(read, file.size(), ed) && run() == Status::Invalid && !a.total);
}
