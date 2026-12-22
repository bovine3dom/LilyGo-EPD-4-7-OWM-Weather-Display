// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.io.*;
import java.util.Arrays;

/** Drive the same acknowledged queue with synthetic contacts or recorded scores. */
public final class RollingWireProbe {
    private static void test() {
        byte[] request = {1, 1, 0, 21, 52, 18, (byte)205, (byte)171};
        AssistPacket p = AssistPacket.parse(request);
        assert p.rollingOnly && p.rolling && !p.motion && !p.raw && !p.forecast && !p.check && !p.network;
        assert p.kind == AssistPacket.SYNC && p.duration == 0 && !p.history;
        assert new AssistPacket.Budget(p, 0, new long[0]).duration == 0;
        for (int kind = 1; kind <= 2; ++kind) {
            request[1] = (byte)kind; request[2] = (byte)(kind == 1 ? 0 : 153);
            request[3] = (byte)(kind == 1 ? 22 : 248);
            byte[] capabilities = Arrays.copyOf(request, 9);
            assert !AssistPacket.negotiated(request, request).rolling;
            capabilities[8] = 1;
            assert !AssistPacket.negotiated(request, capabilities).rolling;
            capabilities[8] = 3;
            AssistPacket a = AssistPacket.negotiated(request, capabilities);
            assert a.rolling && !a.rollingOnly && a.motion && a.duration == (kind == 1 ? 0 : 25000);
        }
        RollingOutbox out = new RollingOutbox();
        out.offer(3000, Double.NaN); out.offer(3000, 1.01);
        assert out.snapshot().take(1, 4000) == null;
        for (int i = 1; i <= 56; ++i) out.offer(i * 3000, -.5);
        RollingOutbox.Transfer t = out.snapshot();
        assert t.dropped == 2;
        for (int i = 0; i < 6; ++i) {
            assert t.take(2, 169000).length == 20;
            assert t.count == 9;
            t.ack();
        }
        assert t.take(2, 169000) == null;
        for (int i = 1; i <= 9; ++i) out.offer(169000 + 4000*i, .4);
        t = out.snapshot();
        assert t.dropped == 5;
        for (int i = 0; i < 6; ++i) {
            assert t.take(3, 206000).length == 12;
            t.ack();
        }
        assert t.take(3, 206000) == null;
        out.offer(211000, .5);
        t = out.snapshot();
        out.offer(214000, -.5);
        assert t.take(4, 212000).length == 12;
        t.ack();
        assert t.take(4, 216000) == null;
        assert out.snapshot().take(4, 216000).length == 12;
        assert out.snapshot().take(4, 394001) == null;
    }

    public static void main(String[] args) throws IOException {
        test();
        RollingOutbox out = new RollingOutbox();
        DataInputStream input = new DataInputStream(new BufferedInputStream(System.in));
        while (true) {
            int id;
            try { id = input.readInt(); } catch (EOFException e) { break; }
            long now = input.readLong();
            int count = input.readInt(), acks = input.readInt();
            for (int i = 0; i < count; ++i) out.offer(input.readLong(), input.readDouble());
            RollingOutbox.Transfer t = out.snapshot();
            for (byte[] p; (p = t.take(id, now)) != null;) {
                System.out.write(p.length);System.out.write(p);
                if (acks-- == 0) break;
                t.ack();
            }
            System.out.write(0);
        }
        System.out.flush();
    }
}
