// SPDX-License-Identifier: GPL-3.0-only
// Host audit: enumerate complete rides through the requested station families for one service day.
// This uses the device page reader. Return an error if any required page or calendar is incomplete.
#include "../tools/ridebook/station_search.hpp"
#include <array>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>
using namespace ridebook::sd;
int main(int argc, char **argv) {
    if (argc < 8 || argc > 14 || argc % 2)
        return 2;
    int n = (argc - 4) / 2, day = std::stoi(argv[3]);
    std::string hash = argv[2];
    uint8_t ed[32];
    if (hash.size() != 64)
        return 2;
    for (int i = 0; i < 32; ++i)
        ed[i] = std::stoul(hash.substr(2 * i, 2), nullptr, 16);
    std::ifstream f(argv[1], std::ios::binary | std::ios::ate);
    if (!f)
        return 2;
    auto size = uint64_t(f.tellg());
    auto rd = [&](uint32_t pg, uint8_t *dst) {
        f.clear();
        f.seekg(uint64_t(pg) * 4096);
        return bool(f.read(reinterpret_cast<char *>(dst), 4096));
    };
    static StationCard card;
    StationCard::Area areas[5];
    std::set<uint32_t> family[5];
    Observation o[5];
    if (!card.open(rd, size, ed) || !card.hasCivilClock() || day < 0 || day > 100000)
        return 2;
    auto zero = card.dayZero(day);
    for (int j = 0; j < n; ++j) {
        o[j] = {std::stoi(argv[4 + 2 * j]), std::stoi(argv[5 + 2 * j]), zero, Event::Arrival};
        if (card.nearby(rd, o[j], 400, areas[j]) != Status::Ok)
            return 2;
        for (unsigned i = 0; i < areas[j].count; ++i)
            family[j].insert(areas[j].sites[i].id);
    }
    std::set<uint32_t> runs;
    for (uint32_t t = 0; t <= card.maxServiceSeconds(); t += 43200) {
        o[0].utc = zero + std::min(t + 21600, card.maxServiceSeconds());
        auto status = card.visit(rd, areas[0], o[0], 21600, 21600, [&](Hit h) {
            if (h.key.day == day)
                runs.insert(h.key.run);
            return true;
        });
        if (status != Status::Ok)
            return 2;
    }
    std::cout << card.zoneName() << '\t' << zero << '\t'
              << (card.basis(day) == Basis::Published ? "published" : "usual") << '\n';
    for (auto id : runs) {
        Run run;
        Reference ref;
        if (!card.run(rd, id, run) || !card.reference(rd, day, run.mask, ref))
            return 2;
        std::vector<std::array<unsigned, 3>> calls;
        char label[96]{};
        for (unsigned k = 0; k < run.count; ++k) {
            Call c;
            Station s;
            if (!card.call(rd, run, k, c))
                return 2;
            if (c.flags == 5 || (c.flags & 16))
                continue;
            if (!card.station(rd, c.site, s))
                return 2;
            for (int j = 0; j < n; ++j)
                if (family[j].count(s.id)) {
                    if (calls.empty() && !card.word(rd, c.word, label))
                        return 2;
                    calls.push_back({unsigned(j), c.arr, c.dep});
                }
        }
        if (calls.size() != unsigned(n))
            continue;
        bool forward = true, back = true;
        for (int j = 0; j < n; ++j) {
            forward &= calls[j][0] == unsigned(j);
            back &= calls[j][0] == unsigned(n - 1 - j);
        }
        if (!forward && !back)
            continue;
        std::cout << id << '\t' << (forward ? 'F' : 'R') << '\t' << label << '\t' << ref.yes << '\t'
                  << ref.opportunities;
        for (auto c : calls)
            std::cout << '\t' << c[1] << '\t' << c[2];
        std::cout << '\n';
    }
}
