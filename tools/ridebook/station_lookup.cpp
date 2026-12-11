// SPDX-License-Identifier: GPL-3.0-only
// Host console for the same fixed-memory timetable reader used in the ESP32-S3 compile check.
#include "station_search.hpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <ctime>
#include <sstream>
#include <string>
#include <stdexcept>
#include <unordered_set>
using namespace ridebook::sd;
// Host-only counters at the reader boundary. A file span is a run of consecutive logical pages, not an SD timing.
struct PageProfile {
    enum Phase { Open, Search, Detail } phase = Open;
    unsigned byTable[3][11]{}, spans = 0;
    uint32_t last = 0;
    std::unordered_set<uint32_t> seen;
    void note(uint32_t page, const uint8_t* data) {
        unsigned t = le16(data+8);
        unsigned table = !page ? 9 : (t<9 && !std::memcmp(data,"RNP1",4) ? t : 10);
        ++byTable[phase][table];
        if (seen.empty() || page != last+1) ++spans;
        seen.insert(page); last=page;
    }
    void write(std::ostream& out) const {
        const char* phases[] = {"open","search","detail"};
        const char* tables[] = {"grid","platform_points","station_records","hours","station_calls","calendars","runs","run_calls","names","header","unknown"};
        out << ",\"io_profile\":{\"page_bytes\":4096,\"unique_pages\":" << seen.size() << ",\"logical_spans\":" << spans;
        for (unsigned i=0;i<3;++i) {
            out << ",\"" << phases[i] << "\":{";
            for (unsigned j=0;j<11;++j) out << (j?",\"":"\"") << tables[j] << "\":" << byTable[i][j];
            out << '}';
        }
        out << '}';
    }
};
static std::string quoted(const char *s) {
    std::ostringstream o;
    o << '"';
    while (*s) {
        unsigned char c = *s++;
        if (c == '"' || c == '\\')
            o << '\\' << c;
        else if (c < 32)
            o << "\\u00" << std::hex << std::setw(2) << std::setfill('0') << int(c) << std::dec;
        else
            o << c;
    }
    o << '"';
    return o.str();
}
static std::string iso(int64_t v) {
    time_t t = time_t(v);
    std::tm day{};
    if (!gmtime_r(&t, &day))
        throw std::runtime_error("UTC out of range");
    char b[32];
    std::strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%SZ", &day);
    return b;
}
static int64_t instant(const char *s) {
    std::tm t{};
    auto end = strptime(s, "%Y-%m-%dT%H:%M:%SZ", &t);
    if (!end || *end)
        throw std::runtime_error("Use YYYY-MM-DDTHH:MM:SSZ");
    auto utc = timegm(&t);
    if (iso(utc) != s)
        throw std::runtime_error("Invalid UTC date");
    return utc;
}
static int32_t coord(const char *s, int bound) {
    size_t i = 0;
    double v = std::stod(s, &i);
    if (s[i] || !std::isfinite(v) || std::abs(v) > bound)
        throw std::runtime_error("Invalid coordinate");
    return std::lround(v * 100000);
}
static unsigned number(const char *s, unsigned max) {
    size_t i = 0;
    auto v = std::stoul(s, &i);
    if (s[i] || v > max)
        throw std::runtime_error("Invalid search limits");
    return v;
}
int main(int argc, char **argv) {
    try {
        bool all=false,top=false,profiled=false;
        while (argc>1) {
            std::string opt=argv[argc-1];
            if (opt=="--all" && !all && !top) all=true;
            else if (opt=="--top" && !all && !top) top=true;
            else if (opt=="--profile" && !profiled) profiled=true;
            else break;
            --argc;
        }
        if (argc < 10 || (argc - 6) % 4 || argc > 22)
            throw std::runtime_error("usage: station_lookup FILE EDITION_SHA256 RADIUS_M EARLY_S LATE_S LAT "
                                     "LON UTC present|arr|dep [...] [--all|--top] [--profile]");
        std::ifstream f(argv[1], std::ios::binary | std::ios::ate);
        if (!f)
            throw std::runtime_error("Cannot open timetable file");
        auto bytes = uint64_t(f.tellg());
        PageProfile profile;
        auto read = [&](uint32_t page, uint8_t *dst) {
            f.clear();
            f.seekg(uint64_t(page) * 4096);
            if (!f.read(reinterpret_cast<char *>(dst), 4096)) return false;
            if (profiled) profile.note(page,dst);
            return true;
        };
        uint8_t edition[32];
        std::string hash(argv[2]);
        if (hash.size() != 64 || hash.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
            throw std::runtime_error("Invalid edition SHA-256");
        for (unsigned i = 0; i < 32; ++i)
            edition[i] = std::stoul(hash.substr(2 * i, 2), nullptr, 16);
        auto radius = number(argv[3], 750), early = number(argv[4], 21600), late = number(argv[5], 21600);
        Observation obs[4];
        auto n = unsigned(argc - 6) / 4;
        unsigned j = 0;
        for (int i = 6; i < argc; i += 4) {
            auto mode = std::string(argv[i + 3]);
            if (mode != "present" && mode != "arr" && mode != "dep")
                throw std::runtime_error("Unknown event kind");
            obs[j++] = {coord(argv[i], 90), coord(argv[i + 1], 180), instant(argv[i + 2]),
                        mode == "present" ? Event::Present
                        : mode == "arr"   ? Event::Arrival
                                          : Event::Departure};
        }
        static StationCard card;
        static StationSearch search;
        if (!card.open(read, bytes, edition))
            throw std::runtime_error("Card edition, size or header check failed");
        std::ostringstream output;
        Answer a;
        Match after{};
        bool another = false;
        unsigned written = 0, searchReads = 0, detailReads = 0;
        Status s;
        do {
            auto before = card.stats.reads;
            profile.phase=PageProfile::Search;
            s = search.query(card, read, obs, n, radius, early, late, a, another ? &after : nullptr);
            searchReads += card.stats.reads - before;
            if (s != Status::Ok)
                break;
            before = card.stats.reads;
            profile.phase=PageProfile::Detail;
            for (unsigned k = 0; k < (top ? std::min(1u, a.shown) : a.shown); ++k) {
                auto m = a.best[k];
                Detail d;
                if (!describe(card, read, m, d))
                    throw std::runtime_error("Failed to read candidate details");
                if (written++)
                    output << ',';
                output << "{\"vehicle\":" << d.run.vehicle << ",\"section\":" << d.run.section
                       << ",\"service_day\":"
                       << quoted(iso(int64_t(m.at.key.day) * 86400).substr(0, 10).c_str())
                       << ",\"score\":" << m.score;
                if (card.hasCivilClock()) {
                    output << ",\"basis\":" << quoted(d.basis == Basis::Usual ? "usual" : "published");
                    if (d.basis == Basis::Usual)
                        output << ",\"reference_month\":"
                               << quoted(iso(int64_t(d.evidence.firstDay) * 86400).substr(0, 7).c_str())
                               << ",\"runs_on\":" << d.evidence.yes
                               << ",\"weekdays\":" << d.evidence.opportunities;
                }
                if (d.occurrenceUnknown)
                    output << ",\"occurrence\":null";
                else {
                    output << ",\"call\":" << m.at.seq << ",\"label\":" << quoted(d.label)
                           << ",\"station\":" << quoted(d.here) << ",\"delta_s\":" << m.at.delta
                           << ",\"arrival_utc\":" << quoted(iso(d.arr).c_str())
                           << ",\"departure_utc\":" << quoted(iso(d.dep).c_str())
                           << ",\"next\":" << (d.hasNext ? quoted(d.next) : "null")
                           << ",\"next_arrival_utc\":"
                           << (d.hasNext && !d.nextApproximate ? quoted(iso(d.nextArr).c_str()) : "null");
                    if (d.nextApproximate)
                        output << ",\"next_estimate_utc\":" << quoted(iso(d.nextArr).c_str());
                }
                output << '}';
                after = m;
            }
            detailReads += card.stats.reads - before;
            another = all && a.shown && a.skipped + a.shown < a.total;
        } while (another);
        // Emit results only after every requested page and label check succeeds.
        bool valid = s == Status::Ok;
        std::cout << "{\"status\":" << quoted(message(s))
                  << ",\"total\":" << (valid ? std::to_string(a.total) : "null")
                  << ",\"usual_total\":" << (valid ? std::to_string(a.usual) : "null")
                  << ",\"clock\":" << quoted(card.zoneName())
                  << ",\"header_reads\":1,\"search_reads\":" << searchReads
                  << ",\"detail_reads\":" << detailReads << ",\"reader_bytes\":" << sizeof(card)
                  << ",\"search_bytes\":" << sizeof(search) << ",\"candidates\":["
                  << (valid ? output.str() : "") << ']';
        if (profiled) profile.write(std::cout);
        std::cout << "}\n";
        return s == Status::Invalid || s == Status::BadInput ? 2 : 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 2;
    }
}
