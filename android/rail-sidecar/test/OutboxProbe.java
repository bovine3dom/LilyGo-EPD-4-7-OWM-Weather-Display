// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;

public final class OutboxProbe {
    private static final long UTC = 1700000000123L, AT = 30000, NOW = AT + 621332;
    private static final AssistPacket first = AssistPacket.parse(new byte[]{1,2,25,(byte)216,1,2,3,4});
    private static final AssistPacket next = AssistPacket.parse(new byte[]{1,2,25,(byte)215,52,18,(byte)205,(byte)171});
    private static final AssistPacket old = AssistPacket.parse(new byte[]{1,2,15,(byte)216,1,2,3,4});
    private static byte[][] epoch(int i) {
        return new byte[][]{first.header(2, UTC+i),
                first.code(12, 123456789012345L+i, 0, 10, 17, -100, .25),
                first.code(24, 123456787654321L+i, 0, 12, 22, 200, .5)};
    }
    private static byte[][] fix() {
        return first.historical(UTC+1, 45, -4, 300, 30, 90);
    }
    private static int word(byte[] b, int i) {
        return ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN).getInt(i);
    }
    private static void send(byte[] b) {
        System.out.write(b.length);
        System.out.write(b, 0, b.length);
    }
    private static void disconnect(int writes, boolean lastAck) {
        SignalOutbox.Pending pending = new SignalOutbox.Pending();
        SignalOutbox a = new SignalOutbox(first, pending);
        assert a.add(AT, epoch(0));
        for (int i = 0; i < writes; ++i) {
            byte[] f = a.take(AT+400, true);
            assert f[0] == (i == 0 ? 0x23 : 0x24);
            if (i < writes-1 || lastAck) {
                SignalOutbox.Codes c = a.ack();
                assert i == 2 ? c != null && c.utc == UTC && !c.retry && c.sv == 0x800800 : c == null;
            }
        }
        a.disconnect();
        if (writes == 3 && lastAck) { assert pending.size() == 0;return; }
        assert pending.size() == 1;
        SignalOutbox legacy = new SignalOutbox(old, pending);
        assert legacy.take(NOW, true) == null;
        SignalOutbox b = new SignalOutbox(next, pending);
        assert b.take(NOW, false) == null;
        byte[] head = b.take(NOW, true);
        assert head[0] == 0x27 && head.length == 16 && word(head, 1) == next.id;
        assert word(head, 6) == 621332 && word(head, 10) == UTC/1000;
        // A newly arrived cache hit waits for the partial epoch.
        b.priorityAt(AT+1, fix());
        b.ack();
        boolean wire = writes == 3 && !lastAck;
        if (wire) send(head);
        for (int i = 1; i <= 2; ++i) {
            byte[] f = b.take(NOW+10*i, false);
            assert f[0] == 0x24 && word(f, 1) == next.id && Arrays.equals(f, 5, 20, epoch(0)[i], 5, 20);
            if (wire) send(f);
            SignalOutbox.Codes receipt = b.ack();
            assert i == 2 ? receipt != null && receipt.utc == UTC && receipt.sv == 0x800800 &&
                    receipt.retry && receipt.source == Integer.toUnsignedLong(first.id) : receipt == null;
        }
        assert b.take(NOW, false)[0] == AssistPacket.HISTORY_TIME;
        b.ack();
        assert b.take(NOW, false)[0] == AssistPacket.HISTORY_POSITION;
        b.disconnect();
        assert pending.size() == 1;
        SignalOutbox c = new SignalOutbox(next, pending);
        assert c.add(NOW, first.sky(new int[0], 0));
        assert c.take(NOW, true)[0] == 0x25;
        c.ack();
        byte[] dated = c.take(NOW+30, true);
        assert dated[0] == AssistPacket.HISTORY_TIME && word(dated, 11) == 621361 && word(dated, 1) == next.id;
        c.ack();
        assert word(c.take(NOW+40, false), 1) == next.id;
        c.ack();
        c.disconnect();
        assert pending.size() == 0;
    }
    private static void fixes() {
        AssistPacket.FixWindow<Integer> window = first.new FixWindow<>();
        assert window.offer(1, UTC, AT, 35, true, true) == null && window.cached;
        assert window.offer(2, UTC+2, AT+2, 300, true, false) == 1 && !window.cached;
        assert window.offer(3, UTC+1, AT+1, 41, true, false) == 3; // late
        assert window.offer(4, UTC+1, AT+1, 41, true, false) == null;
        assert window.offer(5, UTC+2, AT+2, 275, true, false) == null && window.last == 5;
        assert window.offer(6, UTC+3, AT+3, 5, false, false) == 6 && window.last == 5;
        assert window.offer(7, UTC+4, AT+4, 800, true, false) == 5 && window.last == 7;
        AssistPacket legacy = AssistPacket.parse(new byte[]{1,2,15,(byte)217,1,2,3,4});
        window = legacy.new FixWindow<>();
        assert window.offer(1, UTC, AT, 30, true, false) == null;
        assert window.offer(2, UTC+1, AT+1, 90, true, false) == null && window.last == 1;
        assert window.offer(3, UTC+2, AT+2, 18, true, false) == null && window.last == 3;

        SignalOutbox.Pending pending = new SignalOutbox.Pending();
        SignalOutbox a = new SignalOutbox(first, pending);
        assert a.add(AT, epoch(0));
        assert a.take(AT, true)[0] == 0x23;
        for (int i=0; i<45; ++i)
            a.priorityAt(AT+i, first.historical(UTC+i, 45, -4, 300, 30, 90), true);
        for (int i=1; i<=10; ++i) assert a.add(AT+i, epoch(i));
        // Finish the in-flight group before sending the queued positions.
        a.ack();
        assert a.take(AT+50, false)[0] == 0x24;a.ack();
        assert a.take(AT+60, false)[0] == 0x24;assert a.ack() != null;
        assert a.take(AT+75, false)[0] == 0x2a;a.ack();
        assert a.take(AT+80, false)[0] == 0x2b && a.burstFix() && a.fixUtc() == UTC;
        a.disconnect(); // lost final ACK
        assert pending.size() == 55 && pending.dropped == 0;
        for (int i=0; i<45;) {
            SignalOutbox b = new SignalOutbox(next, pending);
            while (i<45 && b.take(NOW, true) != null) {
                b.ack();
                assert b.take(NOW+1, false)[0] == 0x2b;
                assert b.burstFix() && b.fixUtc() == UTC+i;
                b.ack();++i;
            }
            assert b.retries > 0;b.disconnect();
        }
        assert pending.size() == 10;
    }
    public static void main(String[] args) {
        fixes();
        for (int i = 0; i <= 3; ++i) { disconnect(i, false);disconnect(i, true); }
        SignalOutbox.Pending pending = new SignalOutbox.Pending();
        SignalOutbox a = new SignalOutbox(first, pending);
        int limit = SignalOutbox.Pending.CAPACITY;
        for (int i = 0; i < limit+8; ++i) assert a.add(AT+i, epoch(i)) == (i < 11);
        assert a.skipped == limit-3;
        a.disconnect();
        assert pending.size() == limit && pending.dropped == 8;
        SignalOutbox b = new SignalOutbox(next, pending);
        while (b.take(NOW, true) != null) b.ack();
        assert b.retries == 8 && b.writes == 24 && pending.size() == limit-8;
        assert b.take(NOW, false) == null;
        b.disconnect();
        SignalOutbox c = new SignalOutbox(next, pending);
        assert c.take(NOW+Integer.MAX_VALUE, true) == null && pending.dropped == limit;
        pending.keepFix(AT, fix());pending.keepFix(AT, fix());
        assert pending.size() == 1;
        c.priorityAt(AT, fix());
        assert pending.size() == 0;
        // A provider sample and GPS can share a timestamp. Preserve
        // both sources, including when a cached packet needs a retry.
        assert !next.network && next.network(UTC, AT, false, 1, 2, 20) == null;
        AssistPacket provider = AssistPacket.parse(new byte[]{1,2,25,(byte)247,52,18,(byte)205,(byte)171});
        assert provider.network && provider.forecast && provider.history && provider.adaptive && provider.target == 25;
        SignalOutbox.Pending both = new SignalOutbox.Pending();
        SignalOutbox u = new SignalOutbox(provider, both);
        byte[][] net = provider.network(UTC, AT, true, 45.1234567, -4.7654321, 350);
        u.priorityAt(AT, net);
        assert u.take(AT+400, true)[0] == 0x28;
        u.disconnect();both.keepFix(AT, fix());assert both.size() == 2;
        SignalOutbox v = new SignalOutbox(provider, both);
        byte[] time = v.take(NOW, true);
        assert time.length == 20 && time[0] == 0x28 && time[19] == 1;
        assert word(time, 11) == NOW-AT && word(time, 15) == AT;
        send(time);v.ack();send(v.take(NOW+1, true));v.ack();
        assert v.take(NOW+2, true)[0] == 0x2a;
        System.out.flush();
    }
}
