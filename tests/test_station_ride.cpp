// SPDX-License-Identifier: GPL-3.0-only
#include "../tools/ridebook/station_file.hpp"
#include "../tools/ridebook/station_log.hpp"
#include <cassert>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
using namespace ridebook::sd;
struct MemoryFile {
    const std::vector<uint8_t> &content;
    size_t pos = 0, reads = 0, seeks = 0;
    bool shortRead = false, badSeek = false;
    size_t size() { return content.size(); }
    bool seek(uint32_t p) {
        ++seeks;
        pos = p;
        return !badSeek && pos <= size();
    }
    size_t read(uint8_t *dst, size_t n) {
        ++reads;
        auto take = std::min(n - size_t(shortRead), size() - pos);
        std::memcpy(dst, content.data() + pos, take);
        pos += take;
        return take;
    }
};
struct Records {
    std::vector<uint8_t> slots[2];
    unsigned writes = 0, limit = StationLog::MaxBytes;
    bool loseAck = false, io = false;
    int read(unsigned slot, uint8_t *dst, size_t cap) {
        if (io)
            return -1;
        auto &b = slots[slot];
        if (b.size() > cap)
            return int(cap + 1);
        std::copy(b.begin(), b.end(), dst);
        return int(b.size());
    }
    bool write(unsigned slot, const uint8_t *src, size_t n) {
        ++writes;
        auto take = std::min(n, size_t(limit));
        slots[slot].assign(src, src + take);
        return take == n && !loseAck;
    }
};
static void checkpoint(const StationRide &ride, StationCard &card, StationSearch &search,
                       ReadStationPage<MemoryFile> &rd) {
    using S = StationLog::State;
    Records store;
    StationRide recovered, one;
    assert(StationLog::load(store, recovered) == S::Empty);
    assert(one.restore(ride.observations(), 1) && StationLog::save(store, one) == S::Ready);
    auto prior = store;
    assert(StationLog::save(store, ride) == S::Ready);
    auto committed = store.slots[1];
    // Lose power at each byte and before the flash acknowledgement. Reopen using a new session.
    for (unsigned cut = 0; cut < committed.size(); ++cut) {
        auto torn = prior;
        torn.limit = cut;
        assert(StationLog::save(torn, ride) == S::Io);
        assert(StationLog::load(torn, recovered) == S::Ready && recovered.size() == 1);
    }
    for (unsigned byte = 0; byte < committed.size(); ++byte) {
        auto broken = store;
        broken.slots[1][byte] ^= 0x40;
        assert(StationLog::load(broken, recovered) == S::Ready && recovered.size() == 1);
    }
    auto uncertain = prior;
    uncertain.loseAck = true;
    assert(StationLog::save(uncertain, ride) == S::Io && StationLog::save(uncertain, ride) == S::Ready &&
           uncertain.writes == 2);
    assert(StationLog::load(uncertain, recovered) == S::Ready && recovered.size() == 2);
    Answer a;
    Detail d; // Cold reboot in a tunnel: no GPS epoch between loading the record and matching.
    assert(recovered.matches(card, search, rd, 200, 120, 600, a) == Status::Ok && a.total == 1);
    assert(recovered.suggestion(card, rd, d) && d.run.vehicle == 100 && a.best[0].at.delta == 480);
    auto bad = prior;
    bad.slots[0][0] = 0;
    assert(StationLog::load(bad, recovered) == S::Damaged && recovered.size() == 2);
    assert(StationLog::save(bad, ride) == S::Damaged);
    bad.io = true;
    assert(StationLog::save(bad, ride) == S::Io);
    recovered.reset();
    uncertain.loseAck = false;
    assert(StationLog::save(uncertain, recovered) ==
           S::Ready); // A durable trip reset supersedes both old stops.
    assert(recovered.restore(ride.observations(), 2));
    assert(StationLog::load(uncertain, recovered) == S::Ready && !recovered.size());
    Observation invalid = {0, 18000001, 200, Event::Arrival};
    assert(!recovered.restore(&invalid, 1) && !recovered.size());
}
int main(int argc, char **argv) {
    assert(argc == 3);
    std::ifstream f(argv[1], std::ios::binary);
    assert(f.good());
    std::vector<uint8_t> data{std::istreambuf_iterator<char>(f), {}};
    MemoryFile file{data};
    ReadStationPage<MemoryFile> rd{file};
    uint8_t block[4096], ed[32];
    assert(rd(0, block) && file.seeks == 1 && file.reads == 1);
    file.shortRead = true;
    assert(!rd(0, block));
    file.shortRead = false;
    file.badSeek = true;
    assert(!rd(1, block) && file.reads == 2);
    file.badSeek = false;
    assert(!rd(uint32_t(file.size() / 4096), block) && !rd(UINT32_MAX, block) && !rd(0, nullptr) &&
           file.seeks == 3);
    for (unsigned i = 0; i < 32; ++i)
        ed[i] = std::stoul(std::string(argv[2]).substr(2 * i, 2), nullptr, 16);
    StationRide ride;
    StationCard card;
    StationSearch search;
    Answer a;
    StationCard::Area area;
    assert(card.open(rd, file.size(), ed));
    auto matches = [&] { return ride.matches(card, search, rd, 200, 120, 600, a); };
    assert(matches() == Status::NoStation);
    unsigned admissions = 0;
    auto near = [&](const Observation &at) {
        ++admissions;
        return card.nearby(rd, at, 200, area) == Status::Ok;
    };
    constexpr int64_t t = 1796897040;
    constexpr uint32_t tick = 0xfffff000u;
    auto fix = [&](int seconds, int32_t lat, int32_t lon, float speed, float sigma = 10) {
        return ride.measured({lat, lon, t + seconds, tick + uint32_t(seconds) * 1000, speed, sigma}, near);
    };
    auto A = [&](int s, float v) { return fix(s, 4700000, 800000, v); };
    auto B = [&](int s, float v) { return fix(s, 4701000, 802000, v); };
    A(-1, 36);
    for (int s = 0; s < 8; ++s)
        assert(!A(s, 0));
    // A transfer while the stand is settling preserves the first seven
    // seconds. An inbound arrival cannot become the next service's arrival.
    {
        auto next = ride;
        int64_t start, last;
        assert(next.changeTrains(start, last) && start == t && last == t + 7 && !next.size());
        assert(next.measured({4700000, 800000, t + 8, tick + 8000, 0, 10}, [](auto) { return true; }));
        assert(next.observations()[0].event == Event::Present && next.observations()[0].utc == t);
    }
    assert(A(8, 0) && ride.size() == 1 && admissions == 1);
    assert(ride.observations()[0].utc == t && ride.observations()[0].event == Event::Arrival);
    {
        auto next = ride;
        int64_t start, last;
        assert(next.changeTrains(start, last) && next.size() == 1);
        // At the second station, both through services and trains starting
        // there are possible. The earlier platform still influences rank.
        for (int s = 1140; s <= 1148; ++s)
            next.measured({4701000, 802000, t + s, tick + uint32_t(s)*1000, 0, 10}, [](auto) { return true; });
        assert(next.possibleBoarding() && next.size() == 2);
        Answer choices;
        assert(next.matches(card, search, rd, 200, 120, 600, choices) == Status::Ok);
        assert(choices.total == 141 && choices.best[0].score >= StationSearch::OtherStationCost);
        // The same connection with both calls on time gives the through
        // service a lead. A walk is still possible.
        Observation calls[] = {{4700000, 800000, t - 480, Event::Present},
                               {4701000, 802000, t + 660, Event::Arrival}};
        assert(search.query(card, rd, calls, 2, 200, 600, 600, choices, nullptr, nullptr, nullptr, false, true) == Status::Ok);
        assert(choices.total == 141 && !choices.best[0].score && choices.best[1].score > 0);
        calls[0].lat = 0;
        assert(search.query(card, rd, calls, 2, 200, 600, 600, choices, nullptr, nullptr, nullptr, false, true) == Status::Ok);
        assert(choices.total == 141 && choices.best[0].score == StationSearch::OtherStationCost);
    }
    assert(!A(8, 20) && !A(4, 20)); // duplicate and out-of-order GNSS messages
    assert(!A(9, 0) && !A(10, 12) && !A(11, 14));
    for (int i = 1; i <= 5; ++i)
        assert(fix(11+i, 4700000 + 4*i, 800000, 16) == (i == 5));
    assert(ride.size() == 1 && ride.observations()[0].utc == t + 10 &&
           ride.observations()[0].event == Event::Departure);
    ride.gap(); // reception returns at the same platform; keep the measured visit
    for (int s = 100; s < 115; ++s)
        assert(!A(s, 0));
    assert(admissions == 1);
    {
        auto copy = ride;
        auto version = copy.revision();
        Observation proposal{};
        auto next = [&](int s) {
            assert(!copy.measured({4700000, 800000, t + s, tick + uint32_t(s) * 1000, 0, 5}, near));
            return copy.laterPresence(proposal);
        };
        // A new settled cluster after an apparent departure can refresh
        // the search. Keep both the original visit and its measured time.
        for (int s = 115; s <= 250; ++s)
            assert(next(s) == (s == 130 || s == 250));
        assert(proposal.utc == t + 250 && proposal.event == Event::Present && !copy.laterPresence(proposal));
        assert(copy.revision() == version && copy.size() == 1 && admissions == 1);
        assert(copy.observations()[0].utc == t + 10 && copy.observations()[0].event == Event::Departure);
        copy.gap();
        assert(!next(410)); // a single later position gives no settled cluster
    }
    assert(!B(400, 0) && !B(405, 0)); // two isolated fixes do not make a station stop
    ride.gap();
    assert(!fix(600, 4701000, 802000, 0, 100));
    assert(!B(1139, 40));
    for (int s = 1140; s < 1148; ++s)
        assert(!B(s, 0));
    assert(B(1148, 0) && ride.size() == 2 && ride.observations()[1].event == Event::Arrival);
    assert(admissions == 2 && ride.observations()[1].utc == t + 1140);
    Observation elsewhere{};
    assert(!ride.laterPresence(elsewhere));
    {
        auto next = ride;
        int64_t start, last;
        assert(next.changeTrains(start, last) && start == t + 1140 && last == t + 1148);
        assert(next.size() == 1 && next.observations()[0].event == Event::Present);
        assert(next.observations()[0].utc == last && next.observations()[0].lat == 4701000);
        next.gap();
        assert(!next.changeTrains(start, last) && !next.size());
    }
    assert(matches() == Status::Ok && a.total == 1);
    Detail detail;
    assert(ride.suggestion(card, rd, detail) && detail.run.vehicle == 100 && a.best[0].at.delta == 480);
    auto reads = file.reads;
    ride.gap();
    card.clearCache(); // even a completely cold page cache needs no reads
    for (unsigned i = 0; i < 100; ++i) {
        assert(matches() == Status::Ok && a.total == 1 && ride.suggestion(card, rd, detail));
        assert(std::string(detail.next) == "Côte" && file.reads == reads);
    }
    assert(!fix(18000, 4703500, 806000, 0));
    for (int s = 18001; s <= 18010; ++s)
        assert(!fix(s, 4703500, 806000, 0));
    assert(ride.size() == 2 && admissions == 3 && matches() == Status::Ok && a.total == 1);
    card.remove();
    assert(!ride.suggestion(card, rd, detail) && !detail.hasNext);
    assert(matches() == Status::Invalid && !a.total);
    assert(card.open(rd, file.size(), ed));
    assert(matches() == Status::Ok && a.total == 1 && file.reads > reads);
    checkpoint(ride, card, search, rd);
    ride.reset();
    assert(ride.size() == 0 && matches() == Status::NoStation);
    // A stationary receiver advances its clock and repeats 1.9 m/s for a minute.
    // The card query must keep the presence. Even two weak samples before the
    // initial stop cannot provide an arrival time.
    A(-2, 6.8f);
    A(-1, 6.8f);
    for (int s = 0; s <= 8; ++s)
        A(s, 0);
    auto beforeDrift = ride.revision();
    for (int s = 9; s < 69; ++s)
        assert(!A(s, 6.8f));
    assert(ride.revision() == beforeDrift && ride.observations()[0].event == Event::Present);
    assert(ride.observations()[0].utc == t);
    // Correlated speed spikes, less than one position uncertainty apart.
    ride.reset();
    for (int s = 0; s <= 12; ++s)
        A(s, 0);
    assert(!fix(13, 4700000, 800000, 15.5f, 14));
    assert(!fix(14, 4700003, 800000, 15.8f, 14));
    assert(!fix(17, 4700015, 800000, 25.6f, 14));
    ride.gap();
    assert(ride.size() == 1 && ride.observations()[0].event == Event::Present);
    // A genuine low-speed roll clears the error margin. Backdate to the first
    // moving sample across the millis() wrap, with the original platform position.
    ride.reset();
    for (int s = -12; s < -3; ++s)
        A(s, 0);
    for (int s = 0; s <= 10; ++s)
        assert(fix(s - 3, 4700000 + 2*s, 800000, 8, 4) == (s == 10));
    assert(ride.size() == 1 && ride.observations()[0].event == Event::Departure);
    assert(ride.observations()[0].utc == t - 3 && ride.observations()[0].lat == 4700000);
    ride.reset();
    // Cold start at a platform gives a presence, never an invented arrival from a GNSS gap.
    for (int s = 0; s <= 8; ++s)
        A(s, 0);
    assert(ride.size() == 1 && ride.observations()[0].event == Event::Present);
    // Retain the origin and three newest visits even when more real fixes arrive.
    for (unsigned i = 1; i <= 5; ++i) {
        ride.gap();
        for (unsigned s = 100 * i; s <= 100 * i + 8; ++s)
            fix(s, 4700000 + 1000 * int(i % 2), 800000 + 2000 * int(i % 2), 0);
    }
    assert(ride.size() == 4 && ride.observations()[0].utc == t && ride.observations()[1].utc == t + 300 &&
           ride.observations()[3].utc == t + 500);
    // Station detection still admits the stop years after the dated timetable expires.
    StationRide future;
    for (unsigned s = 0; s <= 8; ++s)
        future.measured({4700000, 800000, 2300000000LL + s, s * 1000, 0, 9}, near);
    assert(future.size() == 1 && future.matches(card, search, rd, 200, 120, 600, a) == Status::OutsideDates &&
           !a.total);
    Records full;
    assert(StationLog::save(full, ride) == StationLog::State::Ready && full.slots[0].size() == 84);
    StationRide fresh;
    assert(StationLog::load(full, fresh) == StationLog::State::Ready && fresh.size() == 4);
}
