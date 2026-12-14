// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;
import java.util.Arrays;

public final class AssistProbe {
    // Pipe a recording through the actual wire encoder and the C++ receiver.
    private static void replay(AssistPacket request) throws java.io.IOException {
        java.io.BufferedReader in = new java.io.BufferedReader(new java.io.InputStreamReader(System.in));
        java.io.BufferedOutputStream out = new java.io.BufferedOutputStream(System.out);
        for (String line; (line=in.readLine()) != null;) {
            String[] a = line.split(" ");
            int sv = Integer.parseInt(a[1]);
            byte[][] frames;
            switch (a[0]) {
                case "nav":
                    frames = request.navigation(sv, Integer.parseInt(a[2]), Integer.parseInt(a[3]),
                            java.util.Base64.getDecoder().decode(a[4]));break;
                case "epoch":
                    frames = new byte[][]{request.header(sv, Long.parseLong(a[2]))};break;
                case "code":
                    frames = new byte[][]{request.code(sv, Long.parseLong(a[2]), Double.parseDouble(a[3]),
                            Long.parseLong(a[4]), Double.parseDouble(a[5]), Double.parseDouble(a[6]),
                            Double.parseDouble(a[7]))};break;
                default: throw new AssertionError();
            }
            for (byte[] p : frames) { out.write(p.length);out.write(p); }
        }
        out.flush();
    }
    public static void main(String[] args) throws java.io.IOException {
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
        raw[2] = 15;raw[3] = (byte)(128 | 64 | 32 | 25);
        AssistPacket aid = AssistPacket.parse(raw);
        assert aid.orbits && aid.raw && aid.extended && aid.duration == 15000 && aid.target == 25;
        assert aid.supported(500, 65000) && !aid.supported(500, 65001);
        assert AssistPacket.orbitPause(19, 1, 100, 0) == AssistPacket.LOW_BATTERY;
        assert AssistPacket.orbitPause(32, 1, 99, 100) == AssistPacket.BUDGET;
        assert AssistPacket.orbitPause(20, 1, 100, 100) == 0;
        assert AssistPacket.orbitPause(32, -1, 100, 0) == AssistPacket.FAULT;
        assert !aid.extend(0) && !aid.extend(1) && aid.extend(0x80000001);
        AssistPacket seed = AssistPacket.parse(new byte[]{1,1,60,(byte)249,1,2,3,4});
        assert seed.seed && seed.orbits && seed.raw && seed.duration == 15000 && !seed.manual;
        assert !aid.seed && !AssistPacket.parse(new byte[]{1,1,0,25,1,2,3,4}).seed;
        assert aid.collecting().length == 5 && aid.collecting()[0] == 0x29;
        raw[3] = (byte)(128 | 64 | 25);
        AssistPacket light = AssistPacket.parse(raw);
        assert light.raw && !light.orbits && light.target == 25 && !light.extend(-1);
        assert !light.supported(10, 20001);
        assert aid.navigation(1, 4, 1, new byte[40]) == null;
        assert aid.navigation(1, 1, 1, new byte[39]) == null;
        assert aid.navigation(1, 1, 0, new byte[40]) == null;
        assert !wide.raw && !wide.orbits && !manual.raw;
        byte[][] sky = aid.sky(new int[]{0x084510, 0x001d22, 0x8e0352, 0x120f32, 0x200000, 0x872004}, 6);
        assert sky.length == 3 && sky[0][5] == 6 && sky[1][11] == 0x52 && sky[2][7] == (byte)0x87;
        assert aid.sky(new int[0], 0).length == 1;
        // A 15 s search keeps the default GPS allowance even when its
        // cached observation is ten minutes old.
        assert !light.history && light.historical(1700000000000L,0,0,5,0,0) == null;
        raw[3] = (byte)(128 | 64 | 24);
        AssistPacket cache = AssistPacket.parse(raw);
        assert cache.history && !cache.orbits && cache.target == 25 && cache.duration == 15000;
        assert AssistPacket.parse(new byte[]{1,1,60,(byte)248,1,2,3,4}).history;
        assert cache.historical(0,0,0,10,0,0) == null;
        assert cache.historical(1700000000123L,0,0,Float.NaN,0,0) == null;
        byte[][] cachePair = cache.historical(1700000000123L, 45.1234567, -4.7654321, 300, 83.33f, 90);
        assert cachePair.length == 2 && cachePair[0].length == 15 && cachePair[1].length == 18;
        AssistPacket.dateHistory(cachePair[0], 600123);
        assert cachePair[0][0] == 0x2a && cachePair[1][0] == 0x2b;
        if (args.length > 0 && args[0].equals("history")) {
            for (byte[] part : cachePair) { System.out.write(part.length);System.out.write(part); }
            System.out.flush();
        } else if (args.length > 0) replay(aid);
        else System.out.println("Request, reply, clock, signal frames and separate GPS budgets passed.");
    }
}
