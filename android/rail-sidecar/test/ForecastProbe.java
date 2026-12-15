// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.io.BufferedOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

/** Exercise a local weekly file or a generated week across a GPS Sunday. */
public final class ForecastProbe {
    private static byte[] generate(long first) {
        ByteBuffer b = ByteBuffer.allocate(OrbitForecast.MAX_BYTES).order(ByteOrder.LITTLE_ENDIAN);
        for (int k = 0; k < 84; ++k) for (int i = 1; i <= 32; ++i) {
            long gps = first + k*7200 - 315964800 + 18;
            int t = (int)(gps%604800)/16;
            int j = b.position();
            b.putShort((short)0xceba).putInt(0x07080048);
            b.putInt(j+10, 5154<<19).putInt(j+22, (i-1)<<26).putInt(j+26, 644245094);
            b.putShort(j+54, (short)t).putShort(j+56, (short)((gps/604800)%1024)).putInt(j+58,t);
            b.put(j+72,(byte)(i == 3 ? 3 : 0)).put(j+74,(byte)i).put(j+75,(byte)3);
            int sum = 0;
            for (int n = j+10; n < j+78; n+=4) sum += b.getInt(n);
            b.putInt(j+6,sum).putInt(j+78,0x07080048 + 2*sum);
            b.position(j+82);
        }
        return b.array();
    }
    private static void invalid(long start, byte[] raw) {
        try { new OrbitForecast(start,raw); throw new AssertionError(); }
        catch (IllegalArgumentException expected) { }
    }
    public static void main(String[] args) throws Exception {
        long start = 315964800L-18 + 2449L*604800 + 82*7200 - 1800;
        byte[] raw;
        if (args.length >= 2) { start = Long.parseLong(args[0]); raw = Files.readAllBytes(Path.of(args[1])); }
        else raw = generate(start + 1800);
        OrbitForecast week = new OrbitForecast(start,raw);
        invalid(start, Arrays.copyOf(raw,raw.length-1));
        invalid(start+86400,raw);
        byte[] damaged = raw.clone(); damaged[29] ^= 1; invalid(start,damaged);
        System.arraycopy(raw,0,damaged,0,82); System.arraycopy(raw,0,damaged,82,82); invalid(start,damaged);
        assert week.at(start-1,0) == null && week.at(start+604800,0) == null;
        assert week.at(start,0) != null && week.at(start+604799,0) != null;
        BufferedOutputStream out = new BufferedOutputStream(System.out);
        if (args.length == 3 && args[2].equals("usb")) {
            OrbitForecast.Transfer tx = week.at(System.currentTimeMillis()/1000,0x10203040);
            if (tx == null) throw new IllegalArgumentException("Select a current forecast");
            out.write('O');
            for (byte[] p; (p = tx.next(247)) != null;) {
                out.write(128+(p.length>>4)); out.write(128+(p.length&15));
                for (byte x : p) { out.write(128+((x>>4)&15)); out.write(128+(x&15)); }
            }
            out.write(128); out.write(128); out.flush(); return;
        }
        for (int i = 0; i < OrbitForecast.SLOTS; ++i) {
            long t = week.first+i*7200;
            for (int mtu : new int[]{23,90,247}) {
                OrbitForecast.Transfer tx = week.at(t,0x10203040);
                int writes = 0;
                for (byte[] p; (p = tx.next(mtu)) != null;) {
                    assert p.length <= mtu-3;
                    out.write(p.length); out.write(p); ++writes;
                }
                assert writes == 1 + (mtu==23 ? 6*tx.count : mtu==90 ? tx.count : (tx.count+1)/2);
                out.write(0);
            }
        }
        out.flush();
    }
}
