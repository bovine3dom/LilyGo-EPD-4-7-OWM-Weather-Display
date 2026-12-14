// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;
import java.util.Arrays;

public final class AssistProbe {
    public static void main(String[] args) {
        byte[] raw = {1, 2, 15, 25, 52, 18, (byte)205, (byte)171};
        AssistPacket p = AssistPacket.parse(raw);
        assert p.id == 0xabcd1234 && p.duration == 15000 && p.target == 25;
        assert AssistPacket.parse(null) == null && AssistPacket.parse(new byte[8]) == null;
        raw[1] = 4;
        assert AssistPacket.parse(raw) == null;
        raw[1] = 2;raw[2] = 99;
        assert AssistPacket.parse(raw).duration == 15000;
        byte[] c = p.clock(0x67748580L * 1000 + 128, "Europe/Paris", true);
        assert c.length == 15 && c[0] == 17 && c[9] == (byte)128 && c[10] == 0;
        byte[] f = p.location(0, -0.0000001, 39.5f, .25f, Float.NaN, 257);
        assert Arrays.equals(f, new byte[]{18,52,18,(byte)205,(byte)171,0,0,0,0,-1,-1,-1,-1,40,0,25,0,-1,1,1});
        assert p.location(0,0,5,0,0,5001) == null && p.location(0,0,61,0,0,2) == null;
        assert p.location(0,0,5,Float.NaN,359,0)[17] == 0;
        raw[3] = (byte)(128 | 25);
        AssistPacket wide = AssistPacket.parse(raw);
        assert wide.extended && wide.target == 25 && wide.duration == 15000;
        for (float r : new float[]{.5f, 59.9f, 60f, 60.2f, 60.7f, 143.4f, 300f, 120000f, 1e7f}) {
            byte[] broad = wide.location(0,0,r,Float.NaN,Float.NaN,14900);
            assert broad.length == 20 && broad[0] == 19;
            int bits = ((broad[13] & 255) << 16) | ((broad[14] & 255) << 24);
            float received = Float.intBitsToFloat(bits);
            assert received >= r && received < r * 1.008f;
        }
        assert !wide.supported(0, 0) && !wide.supported(Float.NaN, 0) && !wide.supported(Float.POSITIVE_INFINITY, 0);
        assert !wide.supported(123, 20001) && wide.supported(123, 20000);
        raw[2] = 45;
        assert AssistPacket.parse(raw).supported(300, 49000);
        raw[3] = 25;
        AssistPacket manual = AssistPacket.parse(raw);
        assert manual.manual && manual.duration == 45_000 && !p.manual;
        byte[] miss = manual.miss(0x67748580L * 1000 + 128, "Europe/Paris", AssistPacket.BUDGET, 1439);
        assert miss.length == 18 && miss[0] == 16 && miss[15] == 3 && miss[16] == (byte)159 && miss[17] == 5;
        assert p.miss(0x67748580L * 1000, "UTC", AssistPacket.NO_FIX, 15).length == 15;
        long[] times = {-1,-1,-1,-1,-1,-1};
        for (int i = 0; i < 6; ++i) {
            long now = i * 600000L;
            AssistPacket.Budget plan = new AssistPacket.Budget(p, now, times);
            assert plan.duration == 15000;
            times = plan.book(15000);
            assert new AssistPacket.Budget(p, now + 599999, times).duration == 0;
        }
        assert new AssistPacket.Budget(p, 3600000, times).retryMs == 15000;
        assert new AssistPacket.Budget(p, 3615000, times).duration == 15000;
        // A 1.3 search used one slot. A manual retry uses up to three more
        // immediately. Cancelled or fast searches return the unused slots.
        long[] old = {-1,-1,-1,-1,-1,1000};
        AssistPacket.Budget test = new AssistPacket.Budget(manual, 30000, old);
        assert test.duration == 45000 && test.retryMs == 0;
        assert new AssistPacket.Budget(p, 30000, old).retryMs == 571000;
        assert Arrays.equals(test.book(0), new long[]{-1,-1,-1,-1,1000,30000});
        assert Arrays.equals(test.book(15001), new long[]{-1,-1,-1,1000,30000,45000});
        long[] reserved = test.book(45000);
        assert Arrays.equals(reserved, new long[]{-1,-1,1000,30000,45000,60000});
        AssistPacket.Budget last = new AssistPacket.Budget(manual, 85000, reserved);
        assert last.duration == 30000;
        long[] full = last.book(last.duration);
        assert new AssistPacket.Budget(manual, 120000, full).retryMs == 3496000;
        assert new AssistPacket.Budget(manual, 3615999, full).duration == 0;
        assert new AssistPacket.Budget(manual, 3616000, full).duration == 15000;
        assert new AssistPacket.Budget(manual, 3660000, full).duration == 45000;
        // One session across midnight, starting after 30 days of phone uptime.
        // Keep the hourly budget at both former expiry and the end of a long trip.
        long begin = 30L * 24 * 3600000;
        Arrays.fill(times, -1);
        for (int i = 0; i <= 30 * 6; ++i) {
            long t = begin + i * 600000L;
            AssistPacket.Budget plan = new AssistPacket.Budget(p, t, times);
            // At exactly one hour the first reservation has 15 s left.
            if (i % 7 == 6) {
                assert plan.duration == 0 && plan.retryMs == 15000;
            } else {
                assert plan.duration == 15000 && plan.retryMs == 0;
                times = plan.book(plan.duration);
            }
        }
        System.out.println("Request, reply, age, physical bounds and rolling GPS budget passed.");
    }
}
