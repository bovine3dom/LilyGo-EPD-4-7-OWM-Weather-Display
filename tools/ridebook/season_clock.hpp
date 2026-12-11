// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "regular_week.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace ridebook::sd {
inline uint16_t le16(const uint8_t *b) {
    return b[0] | uint16_t(b[1]) << 8;
}
inline uint32_t le32(const uint8_t *b) {
    return le16(b) | uint32_t(le16(b + 2)) << 16;
}

enum class Basis : uint8_t { Published, Usual };
struct Reference {
    int32_t firstDay = -1; // first day of the reference month, in the provider's civil calendar
    unsigned yes = 0, opportunities = 0;
};
// A short transition list comes from the source agency's IANA zone at build time.
// A GTFS service starts at local noon minus twelve elapsed hours, including on clock-change days.
class SeasonClock {
    struct Change {
        uint16_t since;
        int16_t minutes;
    };
    static constexpr unsigned Cap = 256;
    Change changes[Cap];
    unsigned n = 0;
    int32_t origin = 0;

  public:
    int32_t horizon = 0, months[12]{};
    int minSeconds = 0, maxSeconds = 0;
    char zone[64]{};
    bool open(const uint8_t *p, unsigned bytes, int32_t first, int32_t last) {
        if (bytes < 124)
            return false;
        origin = int32_t(le32(p));
        auto end = int32_t(le32(p + 4));
        n = le16(p + 8);
        if (origin != first - 16 || origin < 0 || end <= last + 1 || end > 100000 || end - origin > 65535 ||
            !n || n > Cap || le16(p + 10) != 1 || 124 + n * 4 > bytes)
            return false;
        horizon = end - 1;
        std::memcpy(zone, p + 12, sizeof(zone));
        if (!zone[0] || zone[63])
            return false;
        for (unsigned i = 0; zone[i]; ++i) {
            char c = zone[i];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' ||
                  c == '_' || c == '-' || c == '+'))
                return false;
        }
        for (unsigned i = 0; i < 12; ++i) {
            int32_t d = int32_t(le32(p + 76 + i * 4));
            months[i] = d;
            if (d == -1)
                continue;
            if (d < first || d > last)
                return false;
            auto c = civil(d);
            if (c.m != int(i + 1) || c.d != 1 || ordinal(c.y + (c.m == 12), c.m % 12 + 1, 1) > last + 1)
                return false;
        }
        for (unsigned i = 0; i < n; ++i) {
            auto q = p + 124 + i * 4;
            auto &c = changes[i];
            c = {le16(q), int16_t(le16(q + 2))};
            if ((!i && c.since) || c.since > uint32_t(end - origin) || c.minutes < -14 * 60 ||
                c.minutes > 14 * 60)
                return false;
            if (i && (c.since <= changes[i - 1].since ||
                      std::abs(int(c.minutes) - changes[i - 1].minutes) >= 1440))
                return false;
            int sec = c.minutes * 60;
            minSeconds = i ? std::min(minSeconds, sec) : sec;
            maxSeconds = i ? std::max(maxSeconds, sec) : sec;
        }
        return true;
    }
    int64_t zero(int32_t day) const {
        auto at = std::upper_bound(changes, changes + n, day - origin,
                                   [](int d, const Change &c) { return d < c.since; });
        return int64_t(day) * 86400 - int((at == changes ? *at : *(at - 1)).minutes) * 60;
    }
};
} // namespace ridebook::sd
