// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "station_ride.hpp"

namespace ridebook::sd {
// Two local records. Store::read(slot,dst,capacity) returns the byte count, zero for an absent key,
// or -1 for an I/O error. Store::write(slot,src,len) commits one key. Only the inactive slot changes.
class StationLog {
    static constexpr unsigned Per = 17;

  public:
    static constexpr unsigned MaxBytes = 16 + Per * StationSearch::History;
    enum class State { Ready, Empty, Damaged, Io };

  private:
    struct Slot {
        uint8_t bytes[MaxBytes]{};
        unsigned n = 0;
        uint32_t seq = 0;
        Observation obs[StationSearch::History]{};
    };
    static void put(uint8_t *p, uint64_t value, unsigned width) {
        while (width--) {
            *p++ = uint8_t(value);
            value >>= 8;
        }
    }
    template <class Store> static State slot(Store &store, unsigned i, Slot &s) {
        int n = store.read(i, s.bytes, MaxBytes);
        if (n < 0)
            return State::Io;
        if (!n)
            return State::Empty;
        auto p = s.bytes;
        if (unsigned(n) > MaxBytes || n < 16 || std::memcmp(p, "RLG1", 4) || p[9] || p[10] || p[11] ||
            p[8] > StationSearch::History || unsigned(n) != 16 + Per * p[8] ||
            le32(p + n - 4) != crc32(p, n - 4))
            return State::Damaged;
        auto seq = le32(p + 4);
        if (!seq || ((seq - 1) & 1) != i)
            return State::Damaged;
        for (unsigned j = 0; j < p[8]; ++j) {
            auto r = p + 12 + Per * j;
            auto clock = uint64_t(le32(r + 8)) | (uint64_t(le32(r + 12)) << 32);
            auto y = int32_t(le32(r)), x = int32_t(le32(r + 4));
            if (!clock || clock > 8640000000ULL || (j && clock <= uint64_t(s.obs[j - 1].utc)) ||
                y < -9000000 || y > 9000000 || x < -18000000 || x > 18000000 ||
                r[16] > unsigned(Event::Departure))
                return State::Damaged;
            s.obs[j] = {y, x, int64_t(clock), Event(r[16])};
        }
        s.n = p[8];
        s.seq = seq;
        return State::Ready;
    }
    template <class Store> static State latest(Store &store, Slot &out) {
        Slot other;
        auto a = slot(store, 0, out);
        auto b = slot(store, 1, other);
        if (a == State::Io || b == State::Io)
            return State::Io;
        if (b == State::Ready && (a != State::Ready || other.seq > out.seq)) {
            out = other;
            return State::Ready;
        }
        if (a == State::Ready)
            return State::Ready;
        return a == State::Empty && b == State::Empty ? State::Empty : State::Damaged;
    }

  public:
    template <class Store> static State load(Store &store, StationRide &ride) {
        Slot s;
        auto state = latest(store, s);
        if (state == State::Ready && !ride.restore(s.obs, s.n))
            return State::Damaged;
        return state;
    }
    template <class Store> static State save(Store &store, const StationRide &ride) {
        Slot prev;
        auto state = latest(store, prev);
        if (state != State::Ready && state != State::Empty)
            return state;
        uint8_t b[MaxBytes]{};
        std::memcpy(b, "RLG1", 4);
        b[8] = ride.size();
        for (unsigned j = 0; j < ride.size(); ++j) {
            auto &o = ride.observations()[j];
            auto p = b + 12 + j * Per;
            put(p, uint32_t(o.lat), 4);
            put(p + 4, uint32_t(o.lon), 4);
            put(p + 8, uint64_t(o.utc), 8);
            p[16] = unsigned(o.event);
        }
        auto n = 16 + ride.size() * Per;
        if (state == State::Ready && prev.n == ride.size() && !std::memcmp(b + 12, prev.bytes + 12, n - 16))
            return State::Ready;
        if (prev.seq == UINT32_MAX)
            return State::Damaged;
        auto next = prev.seq + 1;
        auto i = (next - 1) & 1;
        put(b + 4, next, 4);
        put(b + n - 4, crc32(b, n - 4), 4);
        if (!store.write(i, b, n))
            return State::Io;
        Slot check;
        if (slot(store, i, check) != State::Ready || check.seq != next || check.n != ride.size() ||
            std::memcmp(b, check.bytes, n))
            return State::Io;
        return State::Ready;
    }
};
} // namespace ridebook::sd
