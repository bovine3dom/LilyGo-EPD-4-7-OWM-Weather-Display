// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayDeque;

/** Serialise complete observations on one authenticated connection.
 * All producers and acknowledgements run on the Assist looper. */
final class SignalOutbox {
    private static final class Group {
        final long at;
        final byte[][] parts;
        int next;
        boolean retry, burst;
        Group(long at, byte[][] parts) { this.at = at;this.parts = parts; }
        boolean network() { return parts[0][0] == AssistPacket.NETWORK_TIME; }
        boolean history() { return network() || parts[0][0] == AssistPacket.HISTORY_TIME; }
    }

    /** One paired device for the lifetime of the Assist service. */
    static final class Pending {
        // Leave space for a 45-second manual search with one position and
        // one raw group per second, plus earlier retries and network fixes.
        static final int CAPACITY = 128;
        private final ArrayDeque<Group> groups = new ArrayDeque<>();
        int dropped;
        int size() { return groups.size(); }
        private void keep(Group g) {
            // Differential ranging needs two simultaneous codes. A survey
            // and an orbit broadcast each have a separate, live time base.
            if (g.history()) forget(g.at, g.network());
            else if (g.parts[0][0] != 0x23 || g.parts.length < 3) return;
            if (size() == CAPACITY) { groups.removeFirst();++dropped; }
            g.next = 0;
            g.retry = true;
            groups.addLast(g);
        }
        void keepFix(long at, byte[][] parts) {
            if (parts != null) keep(new Group(at, parts));
        }
        void forgetFix(long at) { forget(at, false); }
        private void forget(long at, boolean network) {
            groups.removeIf(g -> g.history() && g.network() == network && g.at == at);
        }
    }

    private final AssistPacket request;
    private final Pending pending;
    private final ArrayDeque<Group> queue = new ArrayDeque<>(), positions = new ArrayDeque<>();
    private Group current;
    private int queued, retryFrames;
    int writes, skipped, retries;

    SignalOutbox(AssistPacket request, Pending pending) {
        this.request = request;
        this.pending = pending;
    }
    boolean add(long at, byte[][] parts) {
        // Leave headroom for infrequent LNAV broadcasts.
        Group g = new Group(at, parts);
        if (queued + parts.length > (at < 0 ? 56 : 33)) {
            ++skipped;
            pending.keep(g);
            return false;
        }
        queue.addLast(g);
        queued += parts.length;
        return true;
    }
    void priorityAt(long at, byte[][] parts) {
        priorityAt(at, parts, false);
    }
    void priorityAt(long at, byte[][] parts, boolean burst) {
        Group g = new Group(at, parts);
        g.burst = burst;
        pending.forget(at, g.network());
        // FIFO within the priority lane, even for one batched GPS callback.
        // Leave the raw queue allowance intact and finish the in-flight group.
        positions.addLast(g);
    }
    private void retry(long now) {
        while (retries < 8 && pending.size() > 0) {
            Group g = pending.groups.peek();
            if ((g.network() && !request.network) || now < g.at || now - g.at > Integer.MAX_VALUE) {
                pending.groups.remove();
                ++pending.dropped;
                continue;
            }
            if (retryFrames + g.parts.length > 33) return;
            queue.add(pending.groups.remove());
            retryFrames += g.parts.length;
            queued += g.parts.length;
            ++retries;
            return;
        }
    }
    byte[] take(long now, boolean listening) {
        if (current == null) current = positions.pollFirst();
        if (current == null) {
            if (queue.isEmpty() && listening && request.adaptive) retry(now);
            current = queue.pollFirst();
        }
        Group g = current;
        if (g == null) return null;
        long age = Math.max(0, now - g.at);
        byte[] frame = g.parts[g.next++];
        if (g.retry) frame = request.retry(frame, age);
        else if (g.next == 1 && g.at >= 0) {
            if (g.history()) AssistPacket.dateHistory(frame, age);
            else {
                age = Math.min(65535, age);
                frame[6] = (byte)age;
                frame[7] = (byte)(age >>> 8);
            }
        }
        if (!g.history() || g.retry) --queued;
        ++writes;
        return frame;
    }
    // Read only while acknowledging the second frame of a dated GPS fix.
    boolean burstFix() { return current.burst; }
    long fixUtc() {
        ByteBuffer b = ByteBuffer.wrap(current.parts[0]).order(ByteOrder.LITTLE_ENDIAN);
        return Integer.toUnsignedLong(b.getInt(5))*1000 + b.getShort(9);
    }
    // Only the final successful GATT write completes a group. Track the
    // original observation across reconnects, including a lost last ACK.
    static final class Codes {
        final long utc, source, sv;
        final boolean retry;
        Codes(Group g) {
            ByteBuffer b = ByteBuffer.wrap(g.parts[0]).order(ByteOrder.LITTLE_ENDIAN);
            utc = Integer.toUnsignedLong(b.getInt(8))*1000 + b.getShort(12);
            source = Integer.toUnsignedLong(b.getInt(1));
            retry = g.retry;
            long mask = 0;
            for (int i = 1; i < g.parts.length; ++i) mask |= 1L << (g.parts[i][5]-1);
            sv = mask;
        }
    }
    Codes ack() {
        Group g = current;
        if (g == null || g.next != g.parts.length) return null;
        current = null;
        return g.parts[0][0] == 0x23 ? new Codes(g) : null;
    }
    void disconnect() {
        // A lost acknowledgement can mean that the entire group arrived.
        // The badge recognises the original measurement UTC on a retry.
        if (current != null) { pending.keep(current);current = null; }
        while (!positions.isEmpty()) pending.keep(positions.remove());
        while (!queue.isEmpty()) pending.keep(queue.remove());
    }
}
