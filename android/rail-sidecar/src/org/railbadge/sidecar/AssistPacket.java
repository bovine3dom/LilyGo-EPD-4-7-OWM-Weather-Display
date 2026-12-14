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
    static final int SLOT = 15_000;
    final int kind, id, duration, target;
    final boolean manual, extended;

    private AssistPacket(ByteBuffer input) {
        kind = input.get(1);
        id = input.getInt(4);
        // Only the explicit 45-second request supports detailed failure replies.
        manual = kind == POSITION && input.get(2) == 45;
        duration = manual ? 45_000 : Math.min(input.get(2) & 255, 15) * 1000;
        extended = kind == POSITION && (input.get(3) & 128) != 0;
        target = input.get(3) & 127;
    }

    static AssistPacket parse(byte[] value) {
        if (value == null || value.length != 8 || value[0] != 1 || value[1] < PAIR || value[1] > POSITION)
            return null;
        return new AssistPacket(ByteBuffer.wrap(value).order(ByteOrder.LITTLE_ENDIAN));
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

    byte[] miss(long utcMs, String zone, int reason, int detail) {
        byte[] frame = clock(utcMs, zone, false);
        if (!manual) return frame;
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
        if (kind != POSITION || !(Math.abs(lat) <= 90 && Math.abs(lon) <= 180)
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

    // Six 15 s reservations, oldest first. Count a slice until its END is
    // an hour old. Store the full reservation before starting the receiver.
    static final class Budget {
        private final long[] previous;
        private final long start;
        final long retryMs;
        final int duration;

        Budget(AssistPacket request, long now, long[] starts) {
            if (starts.length != 6) throw new IllegalArgumentException();
            previous = starts.clone();
            start = now;
            int free = 0;
            long wait = 0;
            for (long t : starts) {
                if (t < 0 || now - t >= 3_600_000 + SLOT) ++free;
                else if (!request.manual) wait = Math.max(wait, t + 600_000 - now);
            }
            if (free == 0) wait = Math.max(wait, starts[0] + 3_600_000 + SLOT - now);
            retryMs = wait;
            duration = wait == 0 ? Math.min(free * SLOT, request.duration) : 0;
        }

        long[] book(long ms) {
            int n = (int)((Math.min(duration, Math.max(1, ms)) + SLOT - 1) / SLOT);
            long[] times = new long[6];
            System.arraycopy(previous, n, times, 0, times.length - n);
            for (int i = 0; i < n; ++i) times[times.length - n + i] = start + i * SLOT;
            return times;
        }
    }
}
