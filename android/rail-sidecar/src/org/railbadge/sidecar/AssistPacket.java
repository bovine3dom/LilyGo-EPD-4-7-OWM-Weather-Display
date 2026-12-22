// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.UUID;

/** A single request and its response fit the default ATT payload. */
final class AssistPacket {
    static final UUID SERVICE = UUID.fromString("78a1f100-bcb9-476e-98a6-66a01913c631");
    static final UUID DATA = UUID.fromString("78a1f101-bcb9-476e-98a6-66a01913c631");
    static final int PAIR = 0, SYNC = 1, POSITION = 2;
    static final int NO_FIX = 1, WIDE = 2, BUDGET = 3, LOW_BATTERY = 4, GPS_OFF = 5, FAULT = 6, STALE = 7;
    static final int CACHED = 8, ACQUIRED = 9;
    static final int SLOT = 15_000;
    final int kind, id, duration, target;
    final boolean manual, extended, raw, forecast, history, adaptive, network, check, report, motion, rolling, rollingOnly;
    // A check is a zero-duration SYNC. Earlier apps send only the clock.
    static final int NIGHT_PROFILE = 20, ROLLING_PROFILE = 21, CHECK_PROFILE = 22;
    final boolean canStartNight;
    final Night night;

    // Stay below the 22-byte read limit. A full-size read can trigger a read-blob continuation.
    static final class Night {
        final long run;
        final int index, remaining, seconds, polls, replies, withMotion;
        Night(ByteBuffer p) {
            index = p.get(8) & 255;
            run = Integer.toUnsignedLong(p.getInt(9));
            remaining = p.getShort(13) & 65535;
            seconds = p.getShort(15) & 65535;
            polls = p.get(17) & 255;
            replies = p.get(18) & 255;
            withMotion = p.get(19) & 255;
        }
        boolean valid() {
            if (index > 6 || remaining == 0 || remaining > 30000 || replies > polls || withMotion > replies) return false;
            if (index == 0) return seconds == 0 && polls == 0;
            return seconds >= 2400 && seconds <= 2520 && polls <= 40;
        }
    }

    byte[] nightReply(long utc, String zone) {
        if (night != null) return start(5, 0x15).array();
        if (!canStartNight) throw new IllegalStateException();
        byte[] frame = Arrays.copyOf(clock(utc, zone, false), 16);
        frame[15] = 0x15;
        return frame;
    }
    static final int NETWORK_TIME = 0x28, NETWORK_POSITION = 0x29;
    // Raw profile 24 adds separate dated observations. A 1.9 phone
    // interprets this as a 24 m early-stop target and keeps its normal link.
    static final int FORECAST_PROFILE = 23, HISTORY_PROFILE = 24, HISTORY_TIME = 0x2a, HISTORY_POSITION = 0x2b;

    private AssistPacket(ByteBuffer input) {
        // A legacy orbit-only request is now a clock sync. It never starts GPS.
        motion = input.limit() == 9 && (input.get(8) & 1) != 0;
        kind = input.get(1);
        id = input.getInt(4);
        int seconds = input.get(2) & 255;
        manual = kind == POSITION && seconds == 45;
        // Duration bit 7 requests an acquisition outcome, even if a cached
        // fix follows. Earlier badges still get the original 15-byte clock.
        report = kind == POSITION && (seconds == (128 | 25) || seconds == (128 | 15));
        if (report) seconds &= 127;
        canStartNight = kind == SYNC && seconds == 0 && (input.get(3) == FORECAST_PROFILE || input.get(3) == 25)
                && input.limit() == 9 && (input.get(8) & 4) != 0;
        night = input.limit() == 20 ? new Night(input) : null;
        check = kind == SYNC && input.get(2) == 0 && input.get(3) == CHECK_PROFILE;
        extended = check || (kind == POSITION && (input.get(3) & 128) != 0);
        raw = kind == POSITION && extended && (input.get(3) & 64) != 0;
        int profile = input.get(3) & (raw ? 31 : 127);
        forecast = (raw || kind == SYNC) && profile == FORECAST_PROFILE;
        history = check || (raw && (profile == HISTORY_PROFILE || forecast));
        rollingOnly = kind == SYNC && seconds == 0 && profile == ROLLING_PROFILE;
        rolling = rollingOnly || (history && input.limit() == 9 && (input.get(8) & 2) != 0);
        adaptive = history && seconds == 25;
        network = check || (history && (input.get(3) & 32) != 0);
        duration = manual ? 45_000 : adaptive ? 25_000 : Math.min(seconds, 15) * 1000;
        target = history ? 25 : profile;
    }

    static AssistPacket parse(byte[] value) {
        if (value == null || (value.length != 8 && value.length != 20) || value[0] != 1
                || value[1] < PAIR || value[1] > POSITION) return null;
        boolean mark = value[1] == SYNC && value[2] == 0 && value[3] == NIGHT_PROFILE;
        if (mark != (value.length == 20)) return null;
        AssistPacket p = new AssistPacket(ByteBuffer.wrap(value).order(ByteOrder.LITTLE_ENDIAN));
        return mark && !p.night.valid() ? null : p;
    }

    // The second encrypted read can add a capability byte. An older
    // badge returns the same eight bytes on both reads.
    static AssistPacket negotiated(byte[] first, byte[] again) {
        if (parse(first) == null || first.length != 8 || again == null || (again.length != 8 && again.length != 9)
                || !Arrays.equals(first, 0, 8, again, 0, 8)) return null;
        return new AssistPacket(ByteBuffer.wrap(again).order(ByteOrder.LITTLE_ENDIAN));
    }

    private static int motionCode(float v) {
        if (!Float.isFinite(v) || v < 0) return 0;
        return (int)Math.min(255, 1 + Math.ceil(16 * Math.sqrt(v)));
    }
    byte[] withMotion(byte[] header, float speedSigmaMps, float bearingSigmaDeg) {
        if (!motion || (header[0] != 0x11 && header[0] != HISTORY_TIME)) return header;
        int speed = motionCode(speedSigmaMps), bearing = motionCode(bearingSigmaDeg);
        if ((speed | bearing) == 0) return header;
        int n = header.length;
        byte[] frame = Arrays.copyOf(header, n + 2);
        frame[n] = (byte)speed;
        frame[n + 1] = (byte)bearing;
        return frame;
    }

    private ByteBuffer start(int n, int type) {
        return ByteBuffer.allocate(n).order(ByteOrder.LITTLE_ENDIAN).put((byte)type).putInt(id);
    }

    byte[] clock(long utcMs, String zone, boolean fix) {
        int key = 0x811c9dc5;
        for (byte b : zone.getBytes(StandardCharsets.UTF_8)) key = (key ^ (b & 255)) * 16777619;
        return start(15, fix ? 0x11 : 0x10).putInt((int)(utcMs / 1000)).putShort((short)(utcMs % 1000))
                .putInt(key).array();
    }

    byte[] checked(long utcMs, String zone, boolean sharing) {
        if (!check) throw new IllegalStateException();
        byte[] frame = Arrays.copyOf(clock(utcMs, zone, false), 16);
        frame[15] = (byte)(sharing ? 2 : 1);
        return frame;
    }

    byte[] miss(long utcMs, String zone, int reason, int detail) {
        return outcome(utcMs, zone, false, reason, detail);
    }

    byte[] outcome(long utcMs, String zone, boolean fix, int reason, int detail) {
        byte[] frame = clock(utcMs, zone, fix);
        if (!report && (!manual || fix)) return frame;
        return ByteBuffer.wrap(Arrays.copyOf(frame, 18)).order(ByteOrder.LITTLE_ENDIAN)
                .put(15, (byte)reason).putShort(16, (short)detail).array();
    }

    // Older badges validate a whole-metre radius and a five-second cache age.
    // The new receiver accepts every positive finite radius, including the best
    // earlier sample in a search. The acquisition target is only an early stop.
    boolean supported(float radius, long age) {
        return Float.isFinite(radius) && radius > 0 && age >= 0 &&
                (extended ? age <= duration + 5000L : age <= 5000 && radius <= 60);
    }

    byte[] location(double lat, double lon, float accuracy, float speed, float bearing, long age) {
        if (kind != POSITION) return null;
        return encode(lat, lon, accuracy, speed, bearing, age);
    }

    private byte[] encode(double lat, double lon, float accuracy, float speed, float bearing, long age) {
        if (!(Math.abs(lat) <= 90 && Math.abs(lon) <= 180)
                || !supported(accuracy, age)) return null;
        // Upper half of IEEE binary32 (bfloat16). Round a radius up, retaining
        // sub-metre detail without a range/saturation boundary at town scale.
        int radius = extended ? Math.max(1, Math.min(0x7f7f,
                (Float.floatToIntBits(accuracy) + 65535) >>> 16)) : (int)Math.ceil(accuracy);
        int cm = speed >= 0 && speed <= 140 ? Math.round(speed * 100) : 65535;
        int angle = bearing >= 0 && bearing < 360 ? Math.round(bearing / 2) % 180 : 255;
        return start(20, extended ? 0x13 : 0x12).putInt((int)Math.round(lat * 1e7)).putInt((int)Math.round(lon * 1e7))
                .putShort((short)radius).putShort((short)cm).put((byte)angle)
                .putShort((short)age).array();
    }

    // The history header carries measurement UTC, not the current phone
    // clock. The queue inserts elapsed age just before the first write.
    byte[][] historical(long utcMs, double lat, double lon, float accuracy, float speed, float bearing) {
        if (!history || utcMs < 1577836800000L || utcMs >= 2147483647000L) return null;
        byte[] pos = encode(lat, lon, accuracy, speed, bearing, 0);
        if (pos == null) return null;
        byte[] header = start(15, HISTORY_TIME).putInt((int)(utcMs / 1000))
                .putShort((short)(utcMs % 1000)).putInt(0).array();
        pos[0] = HISTORY_POSITION;
        return new byte[][]{header, Arrays.copyOf(pos, 18)};
    }
    // The provider can return the same sample from both calls. Preserve
    // its elapsed timestamp independently of the provider's wall clock.
    byte[][] network(long utcMs, long sampleMs, boolean cached, double lat, double lon, float accuracy) {
        if (!network || sampleMs < 0) return null;
        byte[][] pair = historical(utcMs, lat, lon, accuracy, Float.NaN, Float.NaN);
        if (pair == null) return null;
        pair[0] = ByteBuffer.wrap(Arrays.copyOf(pair[0], 20)).order(ByteOrder.LITTLE_ENDIAN)
                .put(0, (byte)NETWORK_TIME).putInt(15, (int)sampleMs).put(19, (byte)(cached ? 1 : 0)).array();
        pair[1][0] = NETWORK_POSITION;
        return pair;
    }
    static void dateHistory(byte[] header, long ageMs) {
        // Saturation leaves the original UTC intact for the journal.
        ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN).putInt(11, (int)Math.min(0xffffffffL, ageMs));
    }

    byte[][] navigation(int sv, int sub, int status, byte[] slots) {
        if (!raw || sv < 1 || sv > 32 || sub < 1 || sub > 3 || status < 1 || status > 2
                || slots.length != 40) return null;
        byte[][] pieces = new byte[3][];
        for (int i = 0; i < 3; ++i) {
            ByteBuffer b = start(20, 0x20+i).put((byte)sv).put(slots, 14*i, i == 2 ? 12 : 14);
            if (i == 2) b.put((byte)sub).put((byte)status);
            pieces[i] = b.array();
        }
        return pieces;
    }

    // One callback per group. The first frame carries its capture time;
    // bytes 6–7 carry elapsed age, filled when the write starts.
    byte[] header(int count, long utc) {
        return start(14, 0x23).put((byte)count).putShort((short)0)
                .putInt((int)(utc / 1000)).putShort((short)(utc % 1000)).array();
    }
    // Preserve the original UTC and code bytes across BLE requests.
    byte[] retry(byte[] frame, long ageMs) {
        if (frame[0] == 0x23)
            return start(16, 0x27).put(frame[5]).putInt((int)ageMs).put(frame, 8, 6).array();
        byte[] copy = frame[0] == HISTORY_TIME && !motion ? Arrays.copyOf(frame, 15) : frame.clone();
        ByteBuffer.wrap(copy).order(ByteOrder.LITTLE_ENDIAN).putInt(1, id);
        if (copy[0] == HISTORY_TIME || copy[0] == NETWORK_TIME) dateHistory(copy, ageMs);
        return copy;
    }
    // Logarithmic standard errors. Round up to avoid excess precision.
    private static byte scale(double x) {
        return (byte)Math.min(255, Math.ceil(8 * Math.log1p(x) / Math.log(2)));
    }
    // GPS week nanoseconds use 50 of the 56 bits. Earlier badges skip
    // out-of-week rows individually, so a mixed epoch retains its timed pair.
    static final long NO_TOW = 1L << 50, AMBIGUOUS = 1L << 51;
    byte[] code(int sv, long tx, double offset, long sigma, double cn, double rate, double error) {
        return code(sv, tx, offset, sigma, cn, rate, error, true, false);
    }
    byte[] code(int sv, long tx, double offset, long sigma, double cn, double rate, double error,
                boolean tow, boolean ambiguous) {
        if (!raw || sv < 1 || sv > 32 || tx < 0 || tx >= 604800000000000L
                || sigma < 0 || !Float.isFinite((float)offset)) return null;
        if (!tow) tx |= NO_TOW;
        if (ambiguous) tx |= AMBIGUOUS;
        ByteBuffer b = start(20, 0x24).put((byte)sv);
        for (int j = 0; j < 7; ++j) b.put((byte)(tx >>> (8*j)));
        boolean velocity = Math.abs(rate) <= 3276.7 && Double.isFinite(error) && error >= 0;
        return b.putShort((short)(Float.floatToIntBits((float)offset) >>> 16)).put(scale(sigma))
                .put((byte)Math.min(255, Math.max(0, Math.round(cn))))
                .putShort((short)Math.round(rate * 10)).put(velocity ? scale(Math.max(1, error*100)) : 0).array();
    }

    // Keep at most one L1 C/A observation for each satellite in a callback.
    // Prefer a complete time over a coarse time, then a coarse time over phase alone.
    static final class Codes {
        private final byte[][] rows = new byte[32][];
        int mask, phase, coarse;

        void add(byte[] row) {
            if (row == null) return;
            int index = row[5] - 1, bit = 1 << index;
            int flags = (row[12] & 255) >>> 2;
            boolean timed = flags == 0, tow = (flags & 1) == 0;
            if ((mask & bit) != 0) {
                int oldRank = (phase & bit) == 0 ? 2 : (coarse & bit) != 0 ? 1 : 0;
                int rank = timed ? 2 : tow ? 1 : 0;
                if (oldRank > rank || (oldRank == rank && (rows[index][15] & 255) <= (row[15] & 255))) return;
            }
            mask |= bit;
            phase = (phase & ~bit) | (timed ? 0 : bit);
            coarse = (coarse & ~bit) | (!timed && tow ? bit : 0);
            rows[index] = row;
        }
        int timed() { return Integer.bitCount(mask & ~phase); }
        byte[][] frames(AssistPacket request, long utc) {
            int n = Integer.bitCount(mask);
            byte[][] frames = new byte[n + 1][];
            frames[0] = request.header(n, utc);
            int i = 0;
            for (byte[] row : rows) if (row != null) frames[++i] = row;
            return frames;
        }
    }

    byte[][] sky(int[] rays, int n) {
        // Each ray is three bytes: azimuth / 2, elevation and C/N0.
        // Bit 7 of the last byte marks GLONASS for the reception model.
        byte[][] packets = new byte[1+(n+4)/5][];
        packets[0] = start(8, 0x25).put((byte)n).putShort((short)0).array();
        for (int i = 0; i < n; i += 5) {
            ByteBuffer b = start(20, 0x26);
            for (int j = i; j < n && j < i+5; ++j)
                b.put((byte)rays[j]).put((byte)(rays[j]>>>8)).put((byte)(rays[j]>>>16));
            packets[1+i/5] = b.array();
        }
        return packets;
    }

    // Reserve one sample for the final position, which advances the trip clock.
    // Return the other samples for dated delivery on the same connection.
    // The badge identifies a GPS epoch by UTC and orders it by elapsed time.
    final class FixWindow<T> {
        private final java.util.HashSet<Long> dated = new java.util.HashSet<>();
        private long stamp, elapsed;
        private float radius;
        T last;
        boolean cached;

        T offer(T sample, long utc, long at, float accuracy, boolean eligible, boolean fromCache) {
            if (dated.contains(utc)) return null;
            boolean same = last != null && stamp == utc;
            if (!eligible || (history && last != null && !same && at < elapsed)) {
                return history && !same && dated.add(utc) ? sample : null;
            }
            // Single-position receivers retain the tightest radius. Repeated
            // callbacks for one epoch can also refine its pending observation.
            if (last != null && (same || !history) && radius < accuracy) return null;
            T send = null;
            if (history && last != null && !same) {
                dated.add(stamp);
                send = last;
            }
            last = sample;stamp = utc;elapsed = at;radius = accuracy;cached = fromCache;
            return send;
        }
    }

    // One entry per search. Pack the elapsed start tick above the number
    // of milliseconds charged. Keep a charge until its end is an hour old.
    static final class Budget {
        private static final int LIMIT = 90_000, GAP = 600_000, MIN = 1000;
        static final int MAX_ENTRIES = LIMIT / MIN;
        private final long[] active;
        private final long start;
        final long retryMs;
        final int duration;

        private static long charge(long startMs, int ms) {
            return (startMs << 16) | ms;
        }
        static int cost(long entry) { return (int)(entry & 65535); }
        static long[] upgrade(long[] slots) {
            return Arrays.stream(slots).filter(t -> t >= 0).map(t -> charge(t, SLOT)).toArray();
        }
        Budget(AssistPacket request, long now, long[] entries) {
            start = now;
            int n = 0, free = LIMIT;
            long wait = 0, expiry = Long.MAX_VALUE;
            long[] keep = new long[entries.length];
            for (long entry : entries) {
                long t = entry >>> 16;
                int ms = cost(entry);
                long left = t + ms + 3_600_000L - now;
                if (left <= 0) continue;
                keep[n++] = entry;
                free -= ms;
                expiry = Math.min(expiry, left);
                if (!request.manual) wait = Math.max(wait, t + GAP - now);
            }
            active = Arrays.copyOf(keep, n);
            if (free < MIN) wait = Math.max(wait, expiry);
            retryMs = wait;
            int available = free;
            if (request.adaptive) {
                // Reserve ordinary searches due before the next refund.
                // Short fixes and skipped searches can fund a longer try.
                int future = n == 0 ? 5 : (int)((expiry - 1) / (GAP + SLOT));
                available = Math.min(available, Math.max(SLOT, available - future * SLOT));
                // Leave fractions of a one-second measurement interval in the bank.
                if (available > SLOT && available < SLOT + MIN) available = SLOT;
            }
            duration = wait == 0 ? Math.min(available, request.duration) : 0;
        }

        long[] book(long ms) {
            if (duration == 0) return active.clone();
            long[] ledger = Arrays.copyOf(active, active.length + 1);
            // One second minimum bounds the ledger for rapid manual retries.
            ledger[active.length] = charge(start, (int)Math.min(duration, Math.max(MIN, ms)));
            return ledger;
        }
    }

    // Code lock precedes a decoded transmit time. Give a developing
    // pair a chance to resolve even when there is no position solution.
    static final class Acquisition {
        private long lastPair = -1;
        private int peak, latest;
        private boolean timed;
        void observe(long now, int locks, int codes) {
            latest = locks;
            if (locks >= 2) lastPair = now;
            timed |= codes >= 2;
            peak = Math.max(peak, locks);
        }
        boolean extend(long now) {
            return lastPair >= 0 && now - lastPair <= 2500 && latest >= 2 && !timed && latest == peak;
        }
    }
}
