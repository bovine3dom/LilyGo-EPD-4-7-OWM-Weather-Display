// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/** A published GPS week, in CASIC MSG-GPSEPH format. UTC seconds throughout. */
final class OrbitForecast {
    static final int FRAME = 82, STEP = 7200, WEEK = 604800, SLOTS = WEEK / STEP;
    static final int MAX_BYTES = SLOTS * 32 * FRAME;
    private static final long ORIGIN = 315964800L - 18; // GPS epoch minus GPS−UTC
    final long start, first;
    private final byte[] frames;
    private final int[] offsets = new int[SLOTS + 1];

    OrbitForecast(long start, byte[] frames) {
        if (start < 1577836800L || start + WEEK > Integer.MAX_VALUE || frames.length > MAX_BYTES
                || frames.length < SLOTS * FRAME || frames.length % FRAME != 0) throw new IllegalArgumentException();
        this.start = start;
        this.frames = frames;
        ByteBuffer b = ByteBuffer.wrap(frames).order(ByteOrder.LITTLE_ENDIAN);
        first = reference(b, 0);
        if (first < start || first > start + STEP) throw new IllegalArgumentException();
        int slot = 0, mask = 0;
        for (int i = 0; i < frames.length; i += FRAME) {
            // Verify both checksums before publishing any part of the download.
            int sum = 0;
            for (int p = i+10; p < i+78; p += 4) sum += b.getInt(p);
            int sv = frames[i+74] & 255;
            if (b.getShort(i) != (short)0xceba || b.getInt(i+2) != 0x07080048 || b.getInt(i+6) != sum
                    || b.getInt(i+78) != 0x07080048 + 2*sum || sv < 1 || sv > 32
                    || (frames[i+72]&255) > 15 || frames[i+73] != 0 || frames[i+75] != 3
                    || (b.getShort(i+54)&65535) != b.getInt(i+58)) throw new IllegalArgumentException();
            long t = reference(b, i);
            if (t != first + slot*STEP) {
                if (++slot >= SLOTS || t != first + slot*STEP) throw new IllegalArgumentException();
                offsets[slot] = i;
                mask = 0;
            }
            int bit = 1 << (sv-1);
            if ((mask & bit) != 0) throw new IllegalArgumentException();
            mask |= bit;
        }
        if (slot != SLOTS-1) throw new IllegalArgumentException();
        offsets[SLOTS] = frames.length;
    }

    private long reference(ByteBuffer b, int i) {
        int week = b.getShort(i+56) & 65535, toe = (b.getShort(i+54) & 65535)*16;
        if (week >= 1024 || toe >= WEEK) throw new IllegalArgumentException();
        long current = (start - ORIGIN)/WEEK;
        return ORIGIN + (week + ((current - week + 512)/1024)*1024)*WEEK + toe;
    }

    Transfer at(long now, int id) {
        if (now < start || now >= start + WEEK) return null;
        int slot = (int)Math.max(0, Math.min(SLOTS-1, (now - first + STEP/2)/STEP));
        if (Math.abs(now - first - slot*STEP) > STEP) return null;
        return new Transfer(id, now, offsets[slot], offsets[slot+1]);
    }

    /** Independent of the raw observation queue. The two streams can interleave. */
    final class Transfer {
        final int count, id, end;
        final long utc;
        private int cursor, part;
        private boolean header;
        Transfer(int id, long utc, int begin, int end) {
            this.id = id; this.utc = utc; cursor = begin; this.end = end;
            count = (end - begin)/FRAME;
        }
        long issued() { return start; }
        byte[] snapshot() {
            return java.util.Arrays.copyOfRange(frames, end-count*FRAME, end);
        }
        private ByteBuffer packet(int op, int extra) {
            return ByteBuffer.allocate(5+extra).order(ByteOrder.LITTLE_ENDIAN).put((byte)op).putInt(id);
        }
        byte[] next(int mtu) {
            if (!header) {
                header = true;
                return packet(0x2c, 9).putInt((int)start).putInt((int)utc).put((byte)count).array();
            }
            if (cursor >= end) return null;
            int n = Math.min(2, (mtu-8)/FRAME);
            if (part == 0 && n > 0) {
                int size = Math.min(end-cursor, n*FRAME);
                cursor += size;
                return packet(0x33, size).put(frames, cursor-size, size).array();
            }
            int size = Math.min(FRAME-15*part, 15);
            byte[] out = packet(0x2d + part, size).put(frames, cursor+15*part, size).array();
            if (++part == 6) { cursor += FRAME; part = 0; }
            return out;
        }
    }
}
