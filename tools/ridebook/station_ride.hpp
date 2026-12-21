// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "station_search.hpp"
#include "station_still.hpp"
#include "../field_atlas/motion_quality.hpp"
namespace ridebook::sd {
// Feed only measured GNSS epochs with a valid date, measured speed and position accuracy.
// The public ride meter owns dwell statistics. This class supplies evidence for the card query.
struct ReceiverEpoch {
    int32_t lat, lon;
    int64_t utc;
    uint32_t ms;
    float kmh, sigmaM;
    bool phone=false;uint16_t fraction=0;bool deferred=false;
    // Unit course over ground from the receiver. A zero vector means unknown.
    float courseEast=0,courseNorth=0;
    float networkM=NAN; // local rail residual for this measurement, before extrapolation
    uint32_t request=0; // Original Assist request, including deferred measurements.
    field::MotionQuality uncertainty{};
    int64_t stamp()const{return utc*1000+fraction;}
};
class StationRide {
    enum Phase { Idle, Settling, AtStop, Ignored } phase = Idle;
    bool timed = false, moved = false, held = false, eligibleArrival = false, transfer = false;
    static constexpr uint32_t SpeedGap = 3500;
    uint32_t lastMs = 0, motionMs = 0, startMs = 0;
    StationMotion departure;
    int64_t lastUtc = 0, departUtc = 0;
    float stillEvidence = 0;
    Observation firstFix{}, lastStill{}, lastPlace{};
    unsigned count = 0;
    Observation log[StationSearch::History]{};
    uint32_t version = 0, cachedVersion = 0, media = 0, early = 0, late = 0, radius = 0;
    const StationCard *owner = nullptr;
    bool cached = false, hasFooter = false;
    Answer answer{};
    Detail footer{};
    Status state = Status::Ok;
    static float squareDistance(const Observation &a, const Observation &b) {
        float x = float(int64_t(a.lon) - b.lon) * 1.1132f *
                  std::cos(a.lat * (3.14159265358979323846f / 18000000.f));
        float y = float(int64_t(a.lat) - b.lat) * 1.1132f;
        return x * x + y * y;
    }
    void gapMotion() {
        phase = Idle;
        timed = moved = false;
        departUtc = 0;
    }
    bool remember(Observation at, bool replace) {
        if (count && at.utc <= log[count - 1].utc)
            return false;
        if (replace && count)
            log[count - 1] = at;
        else {
            if (count == StationSearch::History) {
                std::move(log + 2, log + count, log + 1);
                --count;
            } // first stop plus the three latest
            log[count++] = at;
        }
        ++version;
        cached = false;
        return true;
    }

  public:
    void reset() { *this = StationRide{}; }
    void gap() { gapMotion(); } // sleep or lost reception: keep the log and the last query
    // The rider changed services. A measured stand still locates the rider,
    // but its arrival time belongs to the previous service.
    bool changeTrains(int64_t &start, int64_t &end) {
        if ((phase != AtStop && phase != Settling) || departUtc) {
            reset();
            return false;
        }
        // Keep the stillness accumulator even if the tap precedes confirmation.
        start = firstFix.utc;
        end = lastStill.utc;
        held = phase == AtStop;
        transfer = true;
        count = held ? 1 : 0;
        if (held)
            log[0] = lastStill; // Present, with the original receiver timestamp.
        moved = eligibleArrival = cached = hasFooter = false;
        ++version;
        return true;
    }
    // The rider can walk to a different station for the next train.
    bool possibleBoarding() const {
        return transfer && count > 1 && log[0].event == Event::Present;
    }
    unsigned size() const { return count; }
    // A continuous stretch of measured stillness. A gap starts a new stretch even at the same stop.
    bool standing(int64_t &start, int64_t &end) const {
        if (phase != AtStop)
            return false;
        start = firstFix.utc;
        end = lastStill.utc;
        return true;
    }
    // At the boarding platform we may have started watching long before departure.
    // Update presence from measured stillness. Preserve arrival times and the measured dwell.
    bool refreshBoarding() {
        return phase == AtStop && count == 1 && log[0].event == Event::Present &&
               lastStill.utc - log[0].utc >= 120 && remember(lastStill, true);
    }
    // After an apparent departure, another settled cluster can still
    // describe the same platform. Advance only the timetable proposal.
    // The visit log keeps the original measured event and dwell.
    bool laterPresence(Observation &proposal) const {
        if (phase != Ignored || !held || count != 1 || log[0].event != Event::Departure ||
            lastStill.utc - std::max(log[0].utc, proposal.utc) < 120 ||
            squareDistance(lastStill, lastPlace) > 200.f * 200.f)
            return false;
        proposal = lastStill;
        return true;
    }
    const Observation *observations() const { return log; }
    uint32_t revision() const { return version; }
    // Restore only recorded GNSS evidence. Motion and candidate identities belong to the current session.
    bool restore(const Observation *events, unsigned n) {
        if (n > StationSearch::History || (n && !events))
            return false;
        Observation copy[StationSearch::History];
        for (unsigned i = 0; i < n; ++i) {
            const auto o = events[i];
            if (o.lat < -9000000 || o.lat > 9000000 || o.lon < -18000000 || o.lon > 18000000 || o.utc <= 0 ||
                o.utc > 8640000000LL || (i && o.utc <= copy[i - 1].utc) ||
                unsigned(o.event) > unsigned(Event::Departure))
                return false;
            copy[i] = o;
        }
        auto next = version + 1;
        reset();
        version = next;
        count = n;
        std::copy_n(copy, n, log);
        if (n) {
            held = true;
            lastPlace = log[n - 1];
            lastUtc = lastPlace.utc;
        }
        return true;
    }
    template <class Admit> bool measured(ReceiverEpoch f, Admit &&nearStation) {
        if (f.lat < -9000000 || f.lat > 9000000 || f.lon < -18000000 || f.lon > 18000000 || f.utc <= 0 ||
            f.utc > 8640000000LL || !std::isfinite(f.kmh) || f.kmh < 0 || f.kmh > 500 ||
            !std::isfinite(f.sigmaM) || f.sigmaM < 0) {
            gapMotion();
            return false;
        }
        if (f.utc <= lastUtc)
            return false; // duplicate RMC/GGA epoch or a regressed receiver clock
        auto dt = f.ms - lastMs;
        int64_t ds = f.utc - lastUtc;
        if (timed && (dt > SpeedGap || ds > 4 || std::abs(int64_t(dt) - ds * 1000) > 2000))
            gapMotion();
        lastMs = f.ms;
        lastUtc = f.utc;
        timed = true;
        Observation pos{f.lat, f.lon, f.utc, Event::Present};
        if (f.kmh >= 5) {
            if (phase == AtStop && departUtc && f.ms - departure.first > StationEvidence::Settle + SpeedGap)
                phase = Idle; // End an unresolved visit at the last measured stand.
            if (phase == AtStop) {
                if (!departUtc) {
                    departure = {};
                    departUtc = f.utc;
                }
                // Place both points in one local metre grid, centred at the stop.
                StationEvidence evidence;
                float scale = 1.1132f * std::cos(firstFix.lat * (3.14159265358979323846f / 18000000.f));
                evidence.raw = {(f.lon - firstFix.lon) * scale, (f.lat - firstFix.lat) * 1.1132f, f.sigmaM};
                departure.observe(f.ms, f.kmh, &evidence, SpeedGap, true);
                if (!departure.proven)
                    return false;
                moved = true;
                motionMs = f.ms;
                auto dep = lastStill;
                dep.utc = departUtc;
                dep.event = Event::Departure;
                phase = Idle;
                departUtc = 0;
                return remember(dep, true);
            }
            if (f.kmh >= StationMotion::FastKmh) {
                moved = true;
                motionMs = f.ms;
            }
            if (held && moved && squareDistance(pos, lastPlace) > 400.f * 400.f)
                held = false;
            phase = Idle;
            departUtc = 0;
            return false;
        }
        departUtc = 0;
        if (f.kmh > 2) {
            if (phase != AtStop)
                phase = Idle;
            return false;
        }
        // Require support for a station-sized cluster. Receiver uncertainty
        // changes the time to confirmation, never the start time of a dwell.
        float distance2 = phase == Idle ? 0 : squareDistance(pos, firstFix);
        if (distance2 > 150.f * 150.f) phase = Idle;
        if (phase == Idle) {
            if (!count) transfer = false; // A new cluster replaced an unconfirmed stand.
            firstFix = lastStill = pos;
            stillEvidence = 0;
            startMs = f.ms;
            eligibleArrival = moved && f.ms - motionMs <= 20000;
            phase = Settling;
            return false;
        }
        lastStill = pos;
        float scale = 50.f * 50.f;
        stillEvidence += dt * scale / (scale + distance2 + 2*f.sigmaM*f.sigmaM);
        if (phase != Settling || f.ms - startMs < 8000 || stillEvidence < 4000)
            return false;
        if (held && squareDistance(pos, lastPlace) <= 200.f * 200.f) {
            // The same platform after a gap gives one visit. A later measured departure may complete it.
            phase = count && log[count - 1].event != Event::Departure ? AtStop : Ignored;
            return false;
        }
        auto at = firstFix;
        at.event = eligibleArrival ? Event::Arrival : Event::Present;
        if (!nearStation(at)) {
            phase = Ignored;
            return false;
        }
        phase = AtStop;
        moved = false;
        held = true;
        lastPlace = at;
        return remember(at, false);
    }
    template <class Read>
    Status matches(StationCard &card, StationSearch &search, Read &rd, unsigned r, unsigned e, unsigned l,
                   Answer &out) {
        if (!count) {
            out = {};
            return Status::NoStation;
        }
        if (!cached || owner != &card || media != card.generation() || cachedVersion != version ||
            radius != r || early != e || late != l) {
            hasFooter = false;
            state = search.query(card, rd, log, count, r, e, l, answer, nullptr, nullptr, nullptr, false, possibleBoarding());
            owner = &card;
            media = card.generation();
            cachedVersion = version;
            radius = r;
            early = e;
            late = l;
            cached = (state != Status::Invalid);
        }
        out = answer;
        return state;
    }
    // Fetch the top suggestion only when its text is visible. A fresh fix or card can change it.
    template <class Read> bool suggestion(StationCard &card, Read &rd, Detail &out) {
        if (!cached || state != Status::Ok || !answer.shown || owner != &card || media != card.generation()) {
            out = {};
            return false;
        }
        if (!hasFooter) {
            if (!describe(card, rd, answer.best[0], footer)) {
                out = {};
                return false;
            }
            hasFooter = true;
        }
        out = footer;
        return true;
    }
};
} // namespace ridebook::sd
