// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayDeque;

/** One queue per selected recording. The sensor worker produces, the GATT looper acknowledges. */
final class RollingOutbox {
    static final int TYPE = 0x14, STEP = 3000, SAMPLES = 9, FRAMES = 6, MAX_AGE = 180_000;
    private static final class Sample {
        final long end;
        final byte score;
        Sample(long end, double score) {
            this.end = end;
            this.score = (byte)Math.round(127 * score);
        }
    }
    private final ArrayDeque<Sample> samples = new ArrayDeque<>();
    private long last = -STEP;
    private int dropped;

    synchronized void offer(long endMs, double score) {
        if (endMs - last < STEP || !(Math.abs(score) <= 1)) return;
        last = endMs;
        if (samples.size() == SAMPLES * FRAMES) { samples.remove(); ++dropped; }
        samples.add(new Sample(endMs, score));
    }

    // Freeze the batch at the read. A GPS search can run for another 45 s.
    // Keep the most recent complete groups if sensor gaps use extra headers.
    synchronized Transfer snapshot() {
        int frames = 0, count = 0, keep = 0;
        long next = -1;
        for (var it = samples.descendingIterator(); it.hasNext();) {
            long end = it.next().end;
            if (count == SAMPLES || end + STEP != next) {
                if (++frames > FRAMES) break;
                count = 0;
            }
            ++count; ++keep;
            next = end;
        }
        while (samples.size() > keep) { samples.remove(); ++dropped; }
        return new Transfer(samples.toArray(new Sample[0]), dropped);
    }

    private synchronized void ack(long end) {
        while (!samples.isEmpty() && samples.element().end <= end) samples.remove();
    }

    final class Transfer {
        private final Sample[] batch;
        private int index;
        final int dropped;
        int count;
        long end;
        private Transfer(Sample[] batch, int dropped) { this.batch = batch; this.dropped = dropped; }

        // The last end time is on the sensor clock. Recompute the age at each
        // write, including a retry with a different request ID. Never fill gaps.
        byte[] take(int id, long now) {
            if (count != 0) throw new IllegalStateException();
            while (index < batch.length && now - batch[index].end > MAX_AGE) ++index;
            if (index == batch.length || now < batch[index].end) return null;
            int first = index;
            do {
                end = batch[index++].end;
            } while (index < batch.length && index - first < SAMPLES && batch[index].end == end + STEP
                    && batch[index].end <= now);
            count = index - first;
            ByteBuffer p = ByteBuffer.allocate(11 + count).order(ByteOrder.LITTLE_ENDIAN);
            p.put((byte)TYPE).putInt(id).putInt((int)end).putShort((short)((now - end + 3) / 4));
            for (int i = first; i < index; ++i) p.put(batch[i].score);
            return p.array();
        }

        void ack() {
            if (count == 0) throw new IllegalStateException();
            RollingOutbox.this.ack(end);
            count = 0;
        }
    }
}
