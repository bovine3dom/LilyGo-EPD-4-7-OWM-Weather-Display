// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "station_card.hpp"
namespace ridebook::sd {
struct Match {
    Hit at{};
    int32_t score = 0;
    bool repeated = false;
};
inline bool ranksBefore(const Match &a, const Match &b) {
    if (a.score != b.score)
        return a.score < b.score;
    if (a.at.basis != b.at.basis)
        return a.at.basis == Basis::Published;
    return before(a.at.key, b.at.key);
}
struct Answer {
    static constexpr unsigned Keep = 12;
    Match best[Keep]{};
    unsigned shown = 0, total = 0, skipped = 0, usual = 0;
    void offer(Match m, const Match *after) {
        ++total;
        usual += m.at.basis == Basis::Usual;
        if (after && !ranksBefore(*after, m)) {
            ++skipped;
            return;
        }
        unsigned i = 0;
        while (i < shown && !ranksBefore(m, best[i]))
            ++i;
        if (i == Keep)
            return;
        if (shown < Keep)
            ++shown;
        for (unsigned j = shown - 1; j > i; --j)
            best[j] = best[j - 1];
        best[i] = m;
    }
};
class StationSearch {
  public:
    static constexpr unsigned History = 4, Keys = 256, Hits = 512;
    struct Observer {
        void* context;
        unsigned source;
        void (*offer)(void*, unsigned, const Match&);
    };
    // Rank a same-station connection ahead of a walk at equal delay.
    // Units are seconds in the station candidate score.
    static constexpr int32_t OtherStationCost = 300;

  private:
    struct Node {
        Hit h;
        int32_t score;
    };
    StationCard::Area areas[History];
    Key seeds[Keys];
    Node paths[2][Hits];
    static int32_t absd(int32_t v) { return v < 0 ? -v : v; }
    static bool ordered(const Hit &previous, const Hit &next, Event from, Event to) {
        if (previous.seq != next.seq)
            return previous.seq < next.seq;
        // A single call can supply arrival, presence and departure in that order.
        return from != Event::Departure && to != Event::Arrival;
    }

  public:
    // The clock of each observation is the one recorded at that stop. Querying in a tunnel needs no live fix.
    template <class Read>
    Status query(StationCard &card, Read &rd, const Observation *obs, unsigned n, unsigned radius,
                 unsigned early, unsigned late, Answer &out, const Match *after = nullptr,
                 const Key *wanted = nullptr, Match *found = nullptr, bool onlyWanted = false,
                 bool possibleBoarding = false, const Observer* observer = nullptr) {
        out = {};
        if (found)
            *found = {{}, INT32_MAX, false};
        if (!obs || !n || n > History || radius > 750 || early > 21600 || late > 21600)
            return Status::BadInput;
        unsigned order[History], ns = 0;
        bool optional = possibleBoarding && n > 1 && obs[0].event == Event::Present;
        bool skipFirst = false;
        for (unsigned j = 0; j < n; ++j) {
            if (j && obs[j].utc <= obs[j - 1].utc)
                return Status::BadInput;
            auto status = card.locate(rd, obs[j], radius, areas[j]);
            if (status != Status::Ok) {
                if (j || !optional || status == Status::Invalid || status == Status::BadInput)
                    return status;
                skipFirst = true;
            }
            order[j] = j;
        }
        if (onlyWanted && wanted) {
            seeds[ns++] = *wanted;
        } else if (n > 1 + unsigned(optional)) {
            // Start the bounded identity set at a quiet observation. Try another if a hub overflows.
            for (unsigned k = 1; k < n; ++k) {
                unsigned at = k, cur = order[k];
                while (at && areas[cur].postings < areas[order[at - 1]].postings) {
                    order[at] = order[at - 1];
                    --at;
                }
                order[at] = cur;
            }
            bool seeded = false;
            for (unsigned k = 0; k < n; ++k) {
                unsigned j = order[k];
                if (!j && optional) continue; // Seed only from required calls.
                ns = 0;
                auto status = card.visit(rd, areas[j], obs[j], early, late, [&](Hit h) {
                    auto it = std::lower_bound(seeds, seeds + ns, h.key, before);
                    if (it != seeds + ns && same(*it, h.key))
                        return true;
                    if (ns == Keys)
                        return false;
                    std::move_backward(it, seeds + ns, seeds + ns + 1);
                    *it = h.key;
                    ++ns;
                    return true;
                });
                if (status == Status::Ok) {
                    seeded = true;
                    break;
                }
                if (status != Status::TooDense)
                    return status;
            }
            if (!seeded)
                return Status::TooDense;
            if (!ns)
                return Status::Ok;
        }
        unsigned previous = 0;
        for (unsigned j = 0; j < n; ++j) {
            if (!j && skipFirst) continue;
            Node *curr = paths[j % 2];
            Node *prev = paths[1 - j % 2];
            unsigned used = 0;
            auto status = card.visit(rd, areas[j], obs[j], early, late, [&](Hit h) {
                if (ns && !std::binary_search(seeds, seeds + ns, h.key, before))
                    return true;
                int32_t cost = absd(h.delta);
                if (j) {
                    auto it = std::lower_bound(prev, prev + previous, h.key,
                                               [](const Node &v, Key k) { return before(v.h.key, k); });
                    // An interchange can include a walk. Charge for the walk once;
                    // a service through both stations competes at its observed delay.
                    int32_t best = j == 1 && optional ? OtherStationCost : INT32_MAX;
                    for (; it != prev + previous && same(it->h.key, h.key); ++it) {
                        if (!ordered(it->h, h, obs[j - 1].event, obs[j].event))
                            continue;
                        best = std::min(best, it->score + 2 * absd(h.delta - it->h.delta));
                    }
                    if (best == INT32_MAX)
                        return true;
                    cost += best;
                }
                if (used == Hits)
                    return false;
                curr[used++] = {h, cost};
                return true;
            });
            if (!j && optional && (status == Status::TooDense || status == Status::OutsideDates ||
                                   (status == Status::Ok && !used)))
                continue;
            if (status != Status::Ok)
                return status;
            if (!used)
                return Status::Ok;
            std::sort(curr, curr + used, [](const Node &a, const Node &b) {
                return same(a.h.key, b.h.key) ? (a.score != b.score ? a.score < b.score : a.h.seq < b.h.seq)
                                              : before(a.h.key, b.h.key);
            });
            previous = used;
            if (j + 1 == n)
                for (unsigned i = 0; i < used;) {
                    auto best = curr[i++];
                    bool multiple = false;
                    while (i < used && same(curr[i].h.key, best.h.key)) {
                        multiple |= curr[i].h.seq != best.h.seq && curr[i].score == best.score;
                        ++i;
                    }
                    Match m{best.h, best.score, multiple};
                    if (found && wanted && same(*wanted, m.at.key))
                        *found = m;
                    if (observer) observer->offer(observer->context, observer->source, m);
                    out.offer(m, after);
                }
        }
        return Status::Ok;
    }
};
struct Detail {
    Run run{};
    Basis basis = Basis::Published;
    Reference evidence{};
    char label[96]{}, here[96]{}, next[96]{};
    int64_t arr = 0, dep = 0, nextArr = 0;
    bool hasNext = false, occurrenceUnknown = false, nextApproximate = false;
};
// Load names and onward times for one result. A repeated station with tied occurrences keeps its next call
// unknown.
template <class Read> bool describe(StationCard &card, Read &rd, const Match &m, Detail &result) {
    result = {};
    Detail d;
    Call c{};
    if (!card.run(rd, m.at.key.run, d.run))
        return false;
    d.basis = card.basis(m.at.key.day);
    if (d.basis != m.at.basis || !card.reference(rd, m.at.key.day, d.run.mask, d.evidence))
        return false;
    if (m.repeated) {
        d.occurrenceUnknown = true;
        result = d;
        return true;
    }
    if (!card.call(rd, d.run, m.at.seq, c) || c.flags >= 16 || c.flags == 5 || !card.word(rd, c.word, d.label))
        return false;
    Station s{};
    if (!card.station(rd, c.site, s) || !card.word(rd, s.word, d.here))
        return false;
    auto zero = card.dayZero(m.at.key.day);
    d.arr = zero + c.arr;
    d.dep = zero + c.dep;
    for (unsigned i = m.at.seq + 1; i < d.run.count; ++i) {
        if (!card.call(rd, d.run, i, c))
            return false;
        if ((c.flags & 15) == 5)
            continue;
        if (!card.station(rd, c.site, s) || !card.word(rd, s.word, d.next))
            return false;
        d.nextApproximate = (c.flags & 16) != 0;
        d.nextArr = zero + c.arr;
        d.hasNext = true;
        break;
    }
    result = d;
    return true;
}
inline const char *message(Status s) {
    switch (s) {
    case Status::Ok:
        return "ok";
    case Status::OutsideArea:
        return "outside area";
    case Status::OutsideDates:
        return "outside dated edition";
    case Status::NoStation:
        return "no nearby rail station";
    case Status::TooDense:
        return "search capacity reached";
    case Status::Invalid:
        return "card read or format error";
    default:
        return "invalid observation";
    }
}
} // namespace ridebook::sd
