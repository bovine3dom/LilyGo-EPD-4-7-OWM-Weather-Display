// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.util.Arrays;

/** Read framed badge requests from stdin. Write the actual replies to stdout. */
public final class PowerProbe {
    private static void accounting() {
        PowerRun phone = new PowerRun(false);
        assert !phone.done() && phone.summary("Stopped").contains("Partial");
        long t = 50_000_000L;
        phone.boundary(t, 4_000_000);
        phone.boundary(t+=PowerRun.HOUR, 3_980_000);
        phone.boundary(t+=PowerRun.HOUR+360_000, 3_952_500);
        phone.block(t-1200);
        phone.block(t-1200);
        assert phone.covered[1] == 1200 && phone.covered[2] == 1800;
        phone.boundary(t+=PowerRun.HOUR, 3_924_500);
        phone.boundary(t+PowerRun.HOUR, 3_898_500);
        assert phone.done() && phone.rate(1) == 25;
        assert phone.summary("").contains("Change +3.5 mA (+5.0, +2.0)");
        phone.charge[0] = Integer.MIN_VALUE;
        assert phone.summary("").contains("Check charge");
        phone.charge[0] = phone.charge[1];
        assert Double.isNaN(phone.rate(0));
        phone.screenMs = 100;
        assert phone.summary("").contains("Screen activity");
    }

    public static void main(String[] args) throws Exception {
        accounting();
        PowerRun link = new PowerRun(true);
        for (int i = -1; i <= 6; ++i) {
            int n = System.in.read();
            assert n == (i == -1 ? 8 : 20);
            byte[] data = System.in.readNBytes(n);
            AssistPacket request = AssistPacket.parse(data);
            assert request != null && request.kind == AssistPacket.SYNC && request.duration == 0;
            if (i == -1) {
                assert !request.canStartNight && request.night == null;
                byte[] again = Arrays.copyOf(data, 9);
                again[8] = (byte)System.in.read();
                request = AssistPacket.negotiated(data, again);
                assert request.canStartNight && request.night == null;
            } else {
                AssistPacket.Night m = request.night;
                assert !request.canStartNight && !request.check && !request.rolling;
                assert m.run == 0xfedcba01L && m.index == i && m.remaining == 1400-70*i;
                assert m.seconds == (i == 0 ? 0 : 2400);
                assert m.withMotion == new int[]{0,0,20,40,40,20,0}[i] && m.withMotion == m.polls;
                link.boundary(2400_000L*i, 4_000_000-14000*i);
                if (i > 0) link.badge[i-1] = 3600.0*70/m.seconds;
                assert AssistPacket.parse(Arrays.copyOf(data, 8)) == null;
                data[19] = 99;
                assert AssistPacket.parse(data) == null;
            }
            byte[] reply = request.nightReply(1797877000123L, "Europe/London");
            System.out.write(reply.length);
            System.out.write(reply);
        }
        assert link.done() && link.summary("").contains("Badge · 120 s +0.0 · 60 s +0.0 mA");
        assert System.in.read() < 0;
    }
}
