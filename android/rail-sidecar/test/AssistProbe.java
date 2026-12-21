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
                    int state = a.length > 8 ? Integer.parseInt(a[8]) : 9;
                    frames = new byte[][]{request.code(sv, Long.parseLong(a[2]), Double.parseDouble(a[3]),
                            Long.parseLong(a[4]), Double.parseDouble(a[5]), Double.parseDouble(a[6]),
                            Double.parseDouble(a[7]), (state & 16392) != 0, (state & 16) != 0)};break;
                default: throw new AssertionError();
            }
            for (byte[] p : frames) { out.write(p.length);out.write(p); }
        }
        out.flush();
    }
    // One line per recorded callback. A blank line ends a search. Delay
    // all writes until that boundary to test a backlog of position pairs.
    private static void bursts(AssistPacket request) throws java.io.IOException {
        java.io.BufferedReader in = new java.io.BufferedReader(new java.io.InputStreamReader(System.in));
        java.io.BufferedOutputStream out = new java.io.BufferedOutputStream(System.out);
        SignalOutbox.Pending pending = new SignalOutbox.Pending();
        SignalOutbox queue = new SignalOutbox(request, pending);
        AssistPacket.FixWindow<String[]> fixes = request.new FixWindow<>();
        for (String line; (line=in.readLine()) != null;) {
            if (!line.isEmpty()) {
                String[] a = line.split(" ");
                String[] prev = fixes.offer(a, Long.parseLong(a[0]), Long.parseLong(a[1]),
                        Float.parseFloat(a[2]), true, false);
                if (prev != null) {
                    byte[][] pair = request.historical(Long.parseLong(prev[0]), 45, -4, Float.parseFloat(prev[2]),
                            Float.parseFloat(prev[3]), Float.parseFloat(prev[4]));
                    pair[0] = request.withMotion(pair[0], Float.parseFloat(prev[5]), Float.parseFloat(prev[6]));
                    queue.priorityAt(Long.parseLong(prev[1])/1000000, pair, true);
                }
                continue;
            }
            String[] last = fixes.last;
            long now = Long.parseLong(last[1])/1000000 + 300;
            for (byte[] p; (p = queue.take(now, false)) != null;) {
                out.write(p.length);out.write(p);queue.ack();
            }
            byte[] header = request.outcome(Long.parseLong(last[0])+300, "UTC", true, AssistPacket.ACQUIRED, 12);
            header = request.withMotion(header, Float.parseFloat(last[5]), Float.parseFloat(last[6]));
            byte[] fix = request.location(45, -4, Float.parseFloat(last[2]), Float.parseFloat(last[3]),
                    Float.parseFloat(last[4]), 300);
            out.write(header.length);out.write(header);out.write(fix.length);out.write(fix);
            fixes = request.new FixWindow<>();
        }
        assert fixes.last == null && pending.size() == 0;
        out.flush();
    }
    public static void main(String[] args) throws java.io.IOException {
        byte[] sync = {1, 1, 0, 22, 52, 18, (byte)205, (byte)171};
        AssistPacket check = AssistPacket.parse(sync);
        assert check.kind == AssistPacket.SYNC && check.check && check.duration == 0;
        assert check.history && check.network && !check.raw && !check.forecast && !check.adaptive;
        assert new AssistPacket.Budget(check, 0, new long[0]).duration == 0;
        assert check.location(0,0,50,0,0,0) == null;
        assert check.historical(1700000000000L, 45, 0, 400, 0, 0)[1][0] == 0x2b;
        assert check.network(1700000000000L, 100, true, 45, 0, 400)[1][0] == 0x29;
        assert check.checked(1700000000000L, "UTC", true)[15] == 2;
        assert check.checked(1700000000000L, "UTC", false)[15] == 1;
        sync[2] = 15;
        assert !AssistPacket.parse(sync).check;
        sync[2] = 0;sync[3] = 23;
        assert !AssistPacket.parse(sync).check && AssistPacket.parse(sync).forecast;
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
        long[] times = {};
        for (int i = 0; i < 6; ++i) {
            long now = i * 600000L;
            AssistPacket.Budget plan = new AssistPacket.Budget(p, now, times);
            assert plan.duration == 15000;
            times = plan.book(15000);
            assert new AssistPacket.Budget(p, now + 599999, times).duration == 0;
        }
        assert new AssistPacket.Budget(p, 3600000, times).retryMs == 15000;
        assert new AssistPacket.Budget(p, 3615000, times).duration == 15000;
        long[] old = AssistPacket.Budget.upgrade(new long[]{-1,-1,-1,-1,-1,1000});
        AssistPacket.Budget test = new AssistPacket.Budget(manual, 30000, old);
        assert test.duration == 45000 && test.retryMs == 0;
        assert new AssistPacket.Budget(p, 30000, old).retryMs == 571000;
        assert AssistPacket.Budget.cost(test.book(0)[1]) == 1000;
        assert AssistPacket.Budget.cost(test.book(15001)[1]) == 15001;
        long[] reserved = test.book(45000);
        AssistPacket.Budget last = new AssistPacket.Budget(manual, 85000, reserved);
        assert last.duration == 30000;
        long[] full = last.book(last.duration);
        assert new AssistPacket.Budget(manual, 120000, full).retryMs == 3496000;
        assert new AssistPacket.Budget(manual, 3615999, full).duration == 0;
        assert new AssistPacket.Budget(manual, 3616000, full).duration == 15000;
        assert new AssistPacket.Budget(manual, 3675000, full).duration == 45000;
        // New badges allow a conditional extension. Old requests retain their ceiling.
        AssistPacket adaptive = AssistPacket.parse(new byte[]{1,2,25,(byte)(192|24),1,2,3,4});
        assert adaptive.adaptive && adaptive.duration == 25000 && !adaptive.manual && !p.adaptive;
        AssistPacket current = AssistPacket.parse(new byte[]{1,2,(byte)(128|25),(byte)(224|23),1,2,3,4});
        assert current.report && current.adaptive && current.duration == 25000 && current.network && current.forecast;
        assert !adaptive.report && adaptive.miss(1700000000000L,"UTC",AssistPacket.LOW_BATTERY,0).length==15;
        byte[] refused = current.miss(1700000000000L,"UTC",AssistPacket.LOW_BATTERY,0);
        assert refused.length==18 && refused[0]==16 && refused[15]==4;
        for (int reason : new int[]{AssistPacket.ACQUIRED, AssistPacket.CACHED, AssistPacket.BUDGET}) {
            byte[] outcome = current.outcome(1700000000000L,"UTC",true,reason,120);
            assert outcome.length==18 && outcome[0]==17 && outcome[15]==reason && outcome[16]==120;
        }
        assert manual.outcome(1700000000000L,"UTC",true,AssistPacket.ACQUIRED,0).length==15;
        assert new AssistPacket.Budget(current,0,new long[0]).duration==15000;
        AssistPacket.Budget first = new AssistPacket.Budget(adaptive, 0, new long[0]);
        assert first.duration == 15000;
        assert new AssistPacket.Budget(adaptive, 600000, first.book(3200)).duration == 25000;
        assert new AssistPacket.Budget(adaptive, 600000, first.book(14700)).duration == 15000;
        assert new AssistPacket.Budget(adaptive, 600000, first.book(9001)).duration == 20999;
        assert new AssistPacket.Budget(adaptive, 1200000, first.book(15000)).duration == 25000;
        // A 20 ms late timer on four successive ordinary searches costs
        // 80 ms, even if the phone reserved extra time on each one.
        long[] late = {};
        for (int i = 0; i < 5; ++i) {
            long t = i == 0 ? 0 : 1200000L + (i-1)*601000L;
            AssistPacket.Budget plan = new AssistPacket.Budget(adaptive, t, late);
            late = plan.book(15020);
        }
        assert new AssistPacket.Budget(adaptive, 3604000, late).duration == 14920;
        // A series of immediate manual retries cannot grow the ledger forever.
        long[] rapid = {};
        for (int i = 0; i < 100; ++i) {
            AssistPacket.Budget plan = new AssistPacket.Budget(manual, i * 500L, rapid);
            rapid = plan.book(1);
        }
        assert rapid.length == AssistPacket.Budget.MAX_ENTRIES;
        AssistPacket.Acquisition progress = new AssistPacket.Acquisition();
        assert !progress.extend(15000);
        progress.observe(13000, 1, 0);assert !progress.extend(15000);
        progress.observe(14000, 3, 0);assert progress.extend(15000) && !progress.extend(18000);
        progress.observe(14500, 3, 2);assert !progress.extend(15000);
        // Long, mixed sessions keep the cap even after disconnects,
        // immediate replies, crashes and manual requests.
        long[] ledger = {};
        long now = 30L * 24 * 3600000;
        java.util.Random random = new java.util.Random(12);
        for (int i = 0; i < 4000; i++) {
            now += random.nextInt(660000);
            AssistPacket.Budget plan = new AssistPacket.Budget(i % 5 == 0 ? manual : adaptive, now, ledger);
            ledger = plan.book(i % 4 == 0 ? plan.duration : random.nextInt(25000));
            long total = 0;
            for (long e : ledger) total += AssistPacket.Budget.cost(e);
            assert total <= 90000;
        }
        // One session across midnight, starting after 30 days of phone uptime.
        long begin = 30L * 24 * 3600000;
        times = new long[0];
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
        assert aid.raw && aid.extended && aid.duration == 15000 && aid.target == 25;
        assert aid.supported(500, 20000) && !aid.supported(500, 20001);
        // Old firmware may request a 60-second probe. Only return the clock.
        AssistPacket seed = AssistPacket.parse(new byte[]{1,1,60,(byte)249,1,2,3,4});
        assert seed.kind == AssistPacket.SYNC && !seed.raw && !seed.forecast;
        raw[3] = (byte)(128 | 64 | 23);
        AssistPacket forecast = AssistPacket.parse(raw);
        assert forecast.forecast && forecast.history && forecast.target == 25;
        assert AssistPacket.parse(new byte[]{1,1,0,23,1,2,3,4}).forecast;
        raw[3] = (byte)(128 | 64 | 25);
        AssistPacket light = AssistPacket.parse(raw);
        assert light.raw && !light.forecast && light.target == 25;
        assert !light.supported(10, 20001);
        assert aid.navigation(1, 4, 1, new byte[40]) == null;
        assert aid.navigation(1, 1, 1, new byte[39]) == null;
        assert aid.navigation(1, 1, 0, new byte[40]) == null;
        assert !wide.raw && !wide.forecast && !manual.raw;
        byte[][] sky = aid.sky(new int[]{0x084510, 0x001d22, 0x8e0352, 0x120f32, 0x200000, 0x872004}, 6);
        assert sky.length == 3 && sky[0][5] == 6 && sky[1][11] == 0x52 && sky[2][7] == (byte)0x87;
        assert aid.sky(new int[0], 0).length == 1;
        // A 15 s search keeps the default GPS allowance even when its
        // cached observation is ten minutes old.
        assert !light.history && light.historical(1700000000000L,0,0,5,0,0) == null;
        raw[3] = (byte)(128 | 64 | 24);
        AssistPacket cache = AssistPacket.parse(raw);
        assert cache.history && !cache.forecast && cache.target == 25 && cache.duration == 15000;
        assert !AssistPacket.parse(new byte[]{1,1,60,(byte)248,1,2,3,4}).history;
        assert cache.historical(0,0,0,10,0,0) == null;
        assert cache.historical(1700000000123L,0,0,Float.NaN,0,0) == null;
        byte[][] cachePair = cache.historical(1700000000123L, 45.1234567, -4.7654321, 300, 83.33f, 90);
        assert cachePair.length == 2 && cachePair[0].length == 15 && cachePair[1].length == 18;
        AssistPacket.dateHistory(cachePair[0], 600123);
        assert cachePair[0][0] == 0x2a && cachePair[1][0] == 0x2b;
        AssistPacket.Codes signals = new AssistPacket.Codes();
        signals.add(cache.code(32, 504123, 10, 3, 25, -30, .1, false, false));
        signals.add(cache.code(4, 1820012, 10, 4, 24, 50, .5, false, true));
        signals.add(cache.code(28, 56004929894085L, 10, 5, 15, -140, .3, true, true));
        assert signals.mask == signals.phase && signals.coarse == 1 << 27 && signals.timed() == 0;
        AssistPacket.Acquisition search = new AssistPacket.Acquisition();
        search.observe(14000, 3, signals.timed());
        assert search.extend(15000);
        signals.add(cache.code(32, 56004929894001L, 10, 5, 19, -20, .5, true, false));
        signals.add(cache.code(32, 999, 10, 1, 25, 30, .1, false, false));
        signals.add(cache.code(4, 604800000000000L, 10, 3, 23, 10, .1, true, false));
        assert signals.timed() == 1 && signals.phase == ((1 << 27) | 8);
        if (args.length > 0 && args[0].equals("phase")) {
            for (byte[] part : signals.frames(cache, 1700000000123L)) {
                byte[] retry = cache.retry(part, 40000);
                System.out.write(retry.length);System.out.write(retry);
            }
            System.out.flush();
            return;
        }
        if (args.length > 0 && args[0].equals("bursts")) {
            raw[2] = (byte)(128 | 25);
            byte[] caps = Arrays.copyOf(raw, 9);caps[8] = 1;
            bursts(AssistPacket.negotiated(raw, caps));
            return;
        }
        if (args.length > 0 && args[0].equals("quality")) {
            raw[2] = (byte)(128 | 25);
            byte[] capabilities = Arrays.copyOf(raw, 9);
            capabilities[8] = 1;
            AssistPacket legacyLink = AssistPacket.negotiated(raw, raw);
            AssistPacket a = AssistPacket.negotiated(raw, capabilities);
            assert a.motion && a.report && a.history && !legacyLink.motion;
            capabilities[7]++;
            assert AssistPacket.negotiated(raw, capabilities) == null;
            byte[] clock = a.outcome(1700000600246L, "UTC", true, AssistPacket.ACQUIRED, 12);
            assert legacyLink.withMotion(clock, 7, 42).length == 18;
            assert a.withMotion(clock, Float.NaN, -1).length == 18;
            System.out.write(a.withMotion(clock, 7.25f, 90));
            System.out.write(a.location(45, 0, 100, 42, 42, 300));
            byte[][] pair = a.historical(1700000000123L, 45, 0, 400, 0, Float.NaN);
            pair[0] = a.withMotion(pair[0], 0, Float.NaN);
            assert legacyLink.retry(pair[0], 42).length == 15;
            for (byte[] part : pair) System.out.write(a.retry(part, 600123));
            System.out.write(a.withMotion(a.clock(1700000600246L, "UTC", true), Float.NaN, 180));
            System.out.write(a.location(45, 0, 100, Float.NaN, 42, 300));
            System.out.flush();
            return;
        }
        if (args.length > 0 && args[0].equals("outcomes")) {
            raw[2] = (byte)(128 | 25);
            AssistPacket a = AssistPacket.parse(raw);
            for (int reason = 1; reason <= AssistPacket.ACQUIRED; ++reason) {
                boolean fix = reason == AssistPacket.LOW_BATTERY || reason >= AssistPacket.CACHED;
                System.out.write(a.outcome(1700000600246L, "UTC", fix, reason, 12));
                if (fix) System.out.write(a.location(45, 0, 100, 0, 0, 300));
            }
            System.out.flush();
            return;
        }
        if (args.length > 0 && args[0].equals("check")) {
            for (byte[][] pair : new byte[][][]{
                    check.historical(1700000000123L, 45, 0, 400, 0, 0),
                    check.network(1700000000123L, 100, false, 45, 0, 100)}) {
                AssistPacket.dateHistory(pair[0], 600123);
                for (byte[] part : pair) { System.out.write(part.length);System.out.write(part); }
            }
            System.out.write(check.checked(1700000600246L, "UTC", true));
            System.out.flush();
        } else if (args.length > 0 && args[0].equals("history")) {
            for (byte[] part : cachePair) { System.out.write(part.length);System.out.write(part); }
            System.out.flush();
        } else if (args.length > 0) replay(aid);
        else System.out.println("Request, reply, clock, signal frames, forecast negotiation and GPS budget passed.");
    }
}
