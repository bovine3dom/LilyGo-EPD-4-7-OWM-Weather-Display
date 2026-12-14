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
        long[] times = {-1,-1,-1,-1,-1,-1};
        for (int i = 0; i < 6; ++i) {
            assert AssistPacket.allowed(i * 600000L, times);
            times[i] = i * 600000L;
            assert !AssistPacket.allowed(times[i]+599999, times);
        }
        assert !AssistPacket.allowed(3600000, times);
        assert AssistPacket.allowed(3615000, times);
        System.out.println("Request, reply, age, physical bounds and rolling GPS budget passed.");
    }
}
