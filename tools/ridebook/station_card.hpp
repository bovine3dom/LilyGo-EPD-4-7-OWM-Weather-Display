// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "season_clock.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#ifdef ARDUINO_ARCH_ESP32
#include <esp_rom_crc.h>
#endif

namespace ridebook::sd {
// Read(page, dst) fills exactly 4096 bytes; it may wrap an SD file or a host file.
// Keep this object and StationSearch off the ESP loop stack. No allocation depends on atlas size.
enum class Status { Ok, OutsideArea, OutsideDates, NoStation, TooDense, Invalid, BadInput };
enum class Event : uint8_t { Present, Arrival, Departure };
struct Observation {
    int32_t lat, lon;
    int64_t utc;
    Event event = Event::Present;
}; // WGS84 E5, UTC seconds
struct Key {
    uint32_t run;
    int32_t day;
}; // local run and original UTC service day, within this edition
inline bool before(Key a, Key b) {
    return a.run != b.run ? a.run < b.run : a.day < b.day;
}
inline bool same(Key a, Key b) {
    return a.run == b.run && a.day == b.day;
}
struct Station {
    uint32_t id, word, start, count, hours, dwell;
};
struct Run {
    uint32_t vehicle, service, first;
    uint16_t section, count, mask;
};
struct Call {
    uint32_t site, arr, dep, word;
    uint8_t flags;
};
struct Hit {
    Key key;
    int32_t delta;
    uint16_t seq;
    Basis basis = Basis::Published;
};
struct CardStats {
    uint32_t reads = 0, rows = 0;
};
inline uint32_t crc32(const uint8_t *b, unsigned n, uint32_t seed = 0) {
#ifdef ARDUINO_ARCH_ESP32
    return esp_rom_crc32_le(seed, b, n);
#else
    constexpr uint32_t t[] = {0,          0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4,
                              0x4db26158, 0x5005713c, 0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
                              0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    uint32_t c = ~seed;
    while (n--) {
        c ^= *b++;
        c = (c >> 4) ^ t[c & 15];
        c = (c >> 4) ^ t[c & 15];
    }
    return ~c;
#endif
}

class StationCard {
    enum Table : unsigned { Grid, Point, Sites, Hour, Post, Mask, Runs, Calls, Text, Tables };
    static constexpr unsigned Page = 4096, Payload = 4080, Slots = 6;
    static constexpr uint32_t No = UINT32_MAX;
    struct Tab {
        uint32_t off, n;
        uint16_t width, cap;
    };
    struct Cache {
        uint32_t page = No, age = 0;
        alignas(4) uint8_t buf[Page];
    };
    Tab tab[Tables]{};
    Cache cache[Slots];
    uint32_t timer = 0, seed = 0, cols = 0, rows = 0, step = 0, days = 0, maxSec = 0, hours = 0, masks = 0,
             maskStride = 0;
    int32_t west = 0, south = 0, east = 0, north = 0, gx = 0, gy = 0, first = 0, last = 0, mf = 0;
    bool ok = false, seasonal = false, mixedTimepoints = false;
    SeasonClock clock;
    uint32_t epoch = 0;
    static bool span(uint32_t start, uint32_t n, uint32_t size) { return start <= size && n <= size - start; }
    template <class Read> const uint8_t *row(Read &rd, Table t, uint32_t index) {
        auto a = tab[t];
        if (!ok || index >= a.n)
            return nullptr;
        uint32_t z = index / a.cap, page = a.off + z;
        Cache *slot = nullptr;
        for (auto &c : cache)
            if (c.page == page) {
                slot = &c;
                break;
            }
        if (!slot) {
            slot = &*std::min_element(cache, cache + Slots, [](auto &a, auto &b) { return a.age < b.age; });
            slot->page = No;
            slot->age = 0;
            ++stats.reads;
            if (!rd(page, slot->buf))
                return nullptr;
            auto p = slot->buf;
            unsigned n = std::min<uint32_t>(a.cap, a.n - z * a.cap);
            if (std::memcmp(p, "RNP1", 4) || le32(p + 4) != page || le16(p + 8) != t || le16(p + 10) != n ||
                crc32(p, Page - 4, seed) != le32(p + Page - 4))
                return nullptr;
            slot->page = page;
        }
        if (++timer == 0) {
            for (auto &c : cache)
                c.age = 0;
            timer = 1;
        }
        slot->age = timer;
        ++stats.rows;
        return slot->buf + 12 + (index % a.cap) * a.width;
    }
    template <class Read> bool num(Read &rd, Table t, uint32_t i, uint32_t &v) {
        auto p = row(rd, t, i);
        if (!p)
            return false;
        v = le32(p);
        return true;
    }
    static int cell(int32_t v, int32_t origin, uint32_t size, uint32_t count) {
        return int(std::clamp<int64_t>((int64_t(v) - origin) / size, 0, count - 1));
    }

  public:
    static constexpr unsigned MaxSites = 48;
    struct Area {
        Station sites[MaxSites];
        uint32_t count = 0;
        uint64_t postings = 0;
    };
    CardStats stats;
    uint32_t generation() const { return epoch; }
    void remove() {
        ok = false;
        clearCache();
        if (!++epoch)
            ++epoch;
    }
    void clearCache() {
        for (auto &c : cache) {
            c.page = No;
            c.age = 0;
        }
        timer = 0;
    }
    template <class Read> bool open(Read &rd, uint64_t bytes, const uint8_t (&edition)[32]) {
        remove();
        stats = {};
        auto p = cache[0].buf;
        ++stats.reads;
        if (!rd(0, p))
            return false;
        mixedTimepoints = !std::memcmp(p, "RNC2", 4) && le16(p + 4) == 2;
        seasonal = mixedTimepoints || (!std::memcmp(p, "RNC1", 4) && le16(p + 4) == 1);
        if (bytes > 1ull << 30 || (!seasonal && (std::memcmp(p, "RNS2", 4) || le16(p + 4) != 2)) ||
            le16(p + 6) != Tables || std::memcmp(p + 8, edition, 32) ||
            (seed = crc32(p, Page - 4)) != le32(p + Page - 4))
            return false;
        west = int32_t(le32(p + 40));
        south = int32_t(le32(p + 44));
        east = int32_t(le32(p + 48));
        north = int32_t(le32(p + 52));
        gx = int32_t(le32(p + 56));
        gy = int32_t(le32(p + 60));
        cols = le32(p + 64);
        rows = le32(p + 68);
        step = le32(p + 72);
        first = int32_t(le32(p + 76));
        last = int32_t(le32(p + 80));
        mf = int32_t(le32(p + 84));
        days = le32(p + 88);
        maxSec = le32(p + 92);
        hours = le32(p + 96);
        masks = le32(p + 100);
        if (masks > 65535)
            return false;
        maskStride = (masks + 7) / 8;
        uint64_t cells = uint64_t(cols) * rows;
        if (west < -17900000 || east > 17900000 || west >= east || south < -8000000 || north > 8000000 ||
            south >= north || first < 0 || last < first || last > 100000 || !days || maxSec >= 14 * 86400 ||
            hours != maxSec / 3600 + 2 || !rows || !cols || cells > 4000000 || step != 5000 || gx > west ||
            gy > south || int64_t(gx) + int64_t(cols) * step <= east ||
            int64_t(gy) + int64_t(rows) * step <= north)
            return false;
        if (seasonal) {
            constexpr unsigned ext = 104 + 12 * Tables;
            if (days > 2048 || mf != first || int64_t(first) + days != int64_t(last) + 1 ||
                !clock.open(p + ext, Page - 4 - ext, first, last))
                return false;
        } else if (days > 1024 || mf != first - int32_t((maxSec + 21600 + 86399) / 86400) ||
                   int64_t(mf) + days != int64_t(last) + 2)
            return false;
        const unsigned widths[] = {4, 12, 24, 4, 16, 1, 20, 20, 1};
        uint64_t next = 1;
        for (unsigned i = 0; i < Tables; ++i) {
            auto q = p + 104 + 12 * i;
            auto &a = tab[i];
            a = {le32(q), le32(q + 4), le16(q + 8), le16(q + 10)};
            if (a.off != next || a.width != widths[i] || a.cap != Payload / a.width)
                return false;
            next += (uint64_t(a.n) + a.cap - 1) / a.cap;
        }
        return ok = (bytes == next * Page && tab[Grid].n == cells + 1 &&
                     tab[Mask].n == (days + (seasonal ? 84u : 0u)) * maskStride);
    }
    template <class Read> bool station(Read &rd, uint32_t i, Station &s) {
        auto p = row(rd, Sites, i);
        if (!p)
            return false;
        s = {le32(p), le32(p + 4), le32(p + 8), le32(p + 12), le32(p + 16), le32(p + 20)};
        return s.word < tab[Text].n && span(s.start, s.count, tab[Post].n) && s.dwell <= maxSec &&
               (s.hours == No ? s.count <= 128 : span(s.hours, hours, tab[Hour].n));
    }
    template <class Read> bool run(Read &rd, uint32_t i, Run &r) {
        auto p = row(rd, Runs, i);
        if (!p)
            return false;
        r = {le32(p), le32(p + 4), le32(p + 8), le16(p + 12), le16(p + 14), le16(p + 16)};
        return !le16(p + 18) && r.count >= 2 && r.mask < masks && span(r.first, r.count, tab[Calls].n);
    }
    template <class Read> bool call(Read &rd, const Run &r, unsigned k, Call &c) {
        if (k >= r.count)
            return false;
        auto p = row(rd, Calls, r.first + k);
        if (!p)
            return false;
        c = {le32(p), le32(p + 4), le32(p + 8), le32(p + 12), p[16]};
        return c.site < tab[Sites].n && c.arr <= c.dep && c.dep <= maxSec && c.word < tab[Text].n &&
               c.flags <= (mixedTimepoints ? 31 : 15);
    }
    template <class Read> bool word(Read &rd, uint32_t off, char (&out)[96]) {
        auto p = row(rd, Text, off);
        if (!p)
            return false;
        unsigned n = p[0];
        if (!n || n >= sizeof(out) || n + 1 > Payload - off % Payload || !span(off, n + 1, tab[Text].n))
            return false;
        std::memcpy(out, p + 1, n);
        out[n] = 0;
        return true;
    }
    uint32_t runCount() const { return ok ? tab[Runs].n : 0; }
    uint32_t maxServiceSeconds() const { return maxSec; }
    bool hasCivilClock() const { return ok && seasonal; }
    const char *zoneName() const { return seasonal ? clock.zone : "UTC"; }
    int64_t dayZero(int32_t d) const { return seasonal ? clock.zero(d) : int64_t(d) * 86400; }
    Basis basis(int32_t d) const { return seasonal && d > last ? Basis::Usual : Basis::Published; }
    bool dated(int64_t utc) const { return ok && utc >= dayZero(first) && utc < dayZero(last + 1); }
    bool searchable(int64_t utc) const {
        return seasonal ? ok && utc >= dayZero(first) && utc < dayZero(clock.horizon + 1) : dated(utc);
    }
    // Shared by station and along-track postings. The civil timetable
    // uses a supported month/weekday only beyond the published range.
    bool maskDay(int32_t d, unsigned &day) const {
        if (d < mf || d > (seasonal ? clock.horizon : mf + int32_t(days) - 1))
            return false;
        day = unsigned(d - mf);
        if (basis(d) == Basis::Usual) {
            unsigned month = unsigned(civil(d).m - 1);
            if (clock.months[month] < 0)
                return false;
            day = days + 7 * month + weekday(d);
        }
        return true;
    }
    template <class Read> bool scheduled(Read &rd, unsigned day, uint16_t mask, bool &yes) {
        if (!ok || mask >= masks || day >= days + (seasonal ? 84u : 0u))
            return false;
        auto bits = row(rd, Mask, day * maskStride + mask / 8);
        if (!bits)
            return false;
        yes = (*bits & (1u << (mask % 8))) != 0;
        return true;
    }
    template <class Read> bool reference(Read &rd, int32_t d, uint16_t mask, Reference &out) {
        out = {};
        if (!ok || mask >= masks)
            return false;
        if (basis(d) == Basis::Published)
            return true;
        if (d > clock.horizon)
            return false;
        auto ref = clock.months[civil(d).m - 1];
        if (ref < 0)
            return false;
        auto c = civil(ref);
        auto end = ordinal(c.y + (c.m == 12), c.m % 12 + 1, 1);
        Reference r;
        r.firstDay = ref;
        for (int i = ref + (weekday(d) - weekday(ref) + 7) % 7; i < end; i += 7) {
            auto p = row(rd, Mask, unsigned(i - first) * maskStride + mask / 8);
            if (!p)
                return false;
            ++r.opportunities;
            r.yes += (*p >> (mask % 8)) & 1;
        }
        if (r.yes < 3 || 4 * r.yes < 3 * r.opportunities)
            return false;
        out = r;
        return true;
    }
    template <class Read> Status locate(Read &rd, const Observation &o, unsigned radius, Area &out) {
        if (!searchable(o.utc)) {
            out.count = 0;
            out.postings = 0;
            return ok ? Status::OutsideDates : Status::Invalid;
        }
        return nearby(rd, o, radius, out);
    }
    // A real station remains usable as evidence after the last published service date.
    template <class Read> Status nearby(Read &rd, const Observation &o, unsigned radius, Area &out) {
        out.count = 0;
        out.postings = 0;
        if (!ok)
            return Status::Invalid;
        if (radius > 750 || unsigned(o.event) > unsigned(Event::Departure))
            return Status::BadInput;
        if (o.lat < south || o.lat > north || o.lon < west || o.lon > east)
            return Status::OutsideArea;
        float lonM = 1.1132f * std::cos(o.lat * (3.14159265358979323846f / 18000000.f));
        int dx = int(std::ceil(radius / lonM)) + 1, dy = int(std::ceil(radius / 1.1132f)) + 1;
        int x0 = cell(o.lon - dx, gx, step, cols), x1 = cell(o.lon + dx, gx, step, cols);
        int y0 = cell(o.lat - dy, gy, step, rows), y1 = cell(o.lat + dy, gy, step, rows);
        uint32_t seen[MaxSites];
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                uint32_t tile = uint32_t(y) * cols + x, a, b;
                if (!num(rd, Grid, tile, a) || !num(rd, Grid, tile + 1, b) || a > b || b > tab[Point].n)
                    return Status::Invalid;
                for (; a < b; ++a) {
                    auto p = row(rd, Point, a);
                    if (!p)
                        return Status::Invalid;
                    int32_t lat = int32_t(le32(p)), lon = int32_t(le32(p + 4));
                    uint32_t id = le32(p + 8);
                    if (int64_t(lat) < int64_t(gy) + int64_t(y) * step ||
                        int64_t(lat) >= int64_t(gy) + int64_t(y + 1) * step ||
                        int64_t(lon) < int64_t(gx) + int64_t(x) * step ||
                        int64_t(lon) >= int64_t(gx) + int64_t(x + 1) * step || id >= tab[Sites].n)
                        return Status::Invalid;
                    float px = float(int64_t(lon) - o.lon) * lonM, py = float(int64_t(lat) - o.lat) * 1.1132f;
                    if (px * px + py * py > float(radius * radius) ||
                        std::find(seen, seen + out.count, id) != seen + out.count)
                        continue;
                    if (out.count == MaxSites)
                        return Status::TooDense;
                    seen[out.count] = id;
                    auto &s = out.sites[out.count++];
                    if (!station(rd, id, s))
                        return Status::Invalid;
                    out.postings += s.count;
                }
            }
        return out.count ? Status::Ok : Status::NoStation;
    }
    template <class Read, class Emit>
    Status visit(Read &rd, const Area &area, const Observation &o, unsigned early, unsigned late, Emit emit) {
        if (!ok)
            return Status::Invalid;
        if (early > 21600 || late > 21600 || area.count > MaxSites)
            return Status::BadInput;
        if (!searchable(o.utc))
            return Status::OutsideDates;
        // A posting belongs to its original service day, even for an arrival at 25:17.
        auto floorDay = [](int64_t t) { return int32_t(t >= 0 ? t / 86400 : (t - 86399) / 86400); };
        auto d0 = floorDay(o.utc - late - maxSec + (seasonal ? clock.minSeconds : 0));
        auto d1 = floorDay(o.utc + early + (seasonal ? clock.maxSeconds : 0));
        if (seasonal) {
            d0 = std::max(d0, first);
            d1 = std::min(d1, clock.horizon);
        } else if (d0 < mf || d1 >= int64_t(mf) + days)
            return Status::OutsideDates;
        for (unsigned si = 0; si < area.count; ++si) {
            auto &s = area.sites[si];
            for (int32_t d = d0; d <= d1; ++d) {
                auto type = basis(d);
                unsigned day;
                if (!maskDay(d, day))
                    continue;
                auto t = o.utc - dayZero(d);
                auto lo = std::max<int64_t>(0, t - late - (o.event == Event::Arrival ? 0 : s.dwell)),
                     hi = std::min<int64_t>(maxSec, t + early);
                if (lo > hi)
                    continue;
                uint32_t a = 0, b = s.count;
                if (s.hours != No &&
                    (!num(rd, Hour, s.hours + uint32_t(lo / 3600), a) ||
                     !num(rd, Hour, s.hours + uint32_t(hi / 3600) + 1, b) || a > b || b > s.count))
                    return Status::Invalid;
                for (uint32_t i = a; i < b; ++i) {
                    auto q = row(rd, Post, s.start + i);
                    if (!q)
                        return Status::Invalid;
                    uint32_t arr = le32(q), dep = le32(q + 4), r = le32(q + 8);
                    uint16_t seq = le16(q + 12), mask = le16(q + 14);
                    if (arr > dep || dep > maxSec || r >= tab[Runs].n || mask >= masks || dep - arr > s.dwell)
                        return Status::Invalid;
                    if (arr < lo)
                        continue;
                    if (arr > hi)
                        break;
                    int64_t expected = o.event == Event::Arrival     ? arr
                                       : o.event == Event::Departure ? dep
                                                                     : std::clamp<int64_t>(t, arr, dep);
                    int64_t delta = t - expected;
                    if (delta < -int(early) || delta > int(late))
                        continue;
                    bool yes;
                    if (!scheduled(rd, day, mask, yes))
                        return Status::Invalid;
                    if (yes) {
                        if (!emit(Hit{{r, d}, int32_t(delta), seq, type}))
                            return Status::TooDense;
                    }
                }
            }
        }
        return Status::Ok;
    }
};
} // namespace ridebook::sd
