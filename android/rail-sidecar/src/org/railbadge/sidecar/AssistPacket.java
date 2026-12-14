// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

/** A single request and its response fit the default ATT payload. */
final class AssistPacket {
    static final UUID SERVICE = UUID.fromString("78a1f100-bcb9-476e-98a6-66a01913c631");
    static final UUID DATA = UUID.fromString("78a1f101-bcb9-476e-98a6-66a01913c631");
    static final int PAIR = 0, SYNC = 1, POSITION = 2;
    final int kind, id, duration, target;

    private AssistPacket(ByteBuffer input) {
        kind = input.get(1);
        id = input.getInt(4);
        duration = Math.min(input.get(2) & 255, 15) * 1000;
        target = Math.min(60, input.get(3) & 255);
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

    byte[] location(double lat, double lon, float accuracy, float speed, float bearing, long age) {
        if (kind != POSITION || !(Math.abs(lat) <= 90 && Math.abs(lon) <= 180 && accuracy > 0
                && accuracy <= 60 && age >= 0 && age <= 5000)) return null;
        int cm = speed >= 0 && speed <= 140 ? Math.round(speed * 100) : 65535;
        int angle = bearing >= 0 && bearing < 360 ? Math.round(bearing / 2) % 180 : 255;
        return start(20, 0x12).putInt((int)Math.round(lat * 1e7)).putInt((int)Math.round(lon * 1e7))
                .putShort((short)Math.ceil(accuracy)).putShort((short)cm).put((byte)angle)
                .putShort((short)age).array();
    }

    // Reserve full windows, including early successes and interrupted starts.
    // The extra window length covers overlap at the start of a rolling hour.
    static boolean allowed(long now, long[] starts) {
        if (starts.length != 6) return false;
        int count = 0;
        for (long start : starts) if (start >= 0) {
            if (start > now || now - start < 600_000) return false;
            if (now - start < 3_615_000) ++count;
        }
        return count < 6;
    }
}
