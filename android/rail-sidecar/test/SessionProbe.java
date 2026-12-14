// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.io.File;
import java.io.IOException;
import java.util.Random;

/** Run the APK's checkpoint writer on a host JVM. All observations are synthetic. */
public final class SessionProbe {
    private static final long START_MS = 315964800000L + 2400 * 604800000L - 18000;
    private static final String START = "{\"type\":\"start\",\"bootNs\":0,\"schema\":1}";
    private static final int[] SYSTEMS = {1, 6, 3, 5};

    private static void second(Session log, Random random, int t) throws IOException {
        long ns = t * 1000000000L;
        long utc = START_MS + t * 1000L;
        String stamp = "\"bootNs\":" + ns + ",\"wallMs\":" + utc;
        StringBuilder raw = new StringBuilder("{\"type\":\"raw\"," + stamp
                + ",\"clock\":{\"timeNs\":" + ns + ",\"fullBiasNs\":-1451520000000000000,"
                + "\"biasNs\":0.315,\"elapsedNs\":" + ns + ",\"discontinuities\":0,\"leapS\":18},"
                + "\"full\":true,\"signals\":[");
        StringBuilder sky = new StringBuilder("{\"type\":\"sky\"," + stamp + ",\"satellites\":[");
        for (int n = 0; n < 32; n++) {
            if (n > 0) { raw.append(','); sky.append(','); }
            String both = "{\"system\":" + SYSTEMS[n / 8] + ",\"sv\":" + (n % 8 + 1)
                    + ",\"hz\":1575420000,\"cn0\":" + (22 + random.nextFloat() * 18);
            sky.append(both).append(",\"azDeg\":" + random.nextFloat() * 360
                    + ",\"elDeg\":" + random.nextFloat() * 90
                    + ",\"used\":true,\"ephemeris\":true,\"almanac\":true}");
            raw.append(both).append(",\"state\":47,\"offsetNs\":0,\"txNs\":"
                    + (ns - 68000000 - random.nextInt(16000000)) + ",\"txSigmaNs\":19,"
                    + "\"code\":\"C\",\"rateMps\":" + random.nextDouble() * 500
                    + ",\"rateSigmaMps\":" + random.nextFloat() + ",\"adrState\":17,"
                    + "\"adrM\":" + random.nextDouble() * 38000 + ",\"adrSigmaM\":" + random.nextFloat()
                    + ",\"multipath\":0,\"basebandCn0\":" + random.nextFloat() * 32 + "}");
        }
        log.line(raw.append("]}").toString());
        log.line(sky.append("]}").toString());
        if (t % 3600 < 3300) {
            log.line("{\"type\":\"fix\"," + stamp + ",\"elapsedNs\":" + ns + ",\"utcMs\":" + utc
                    + ",\"lat\":47.1,\"lon\":9,\"accuracyM\":5.1,\"mock\":false}");
        }
        // One exchange per ten minutes, including the first after each
        // blackout. Both the cached and live positions become shared data.
        if (t % 600 == 20) {
            long age = t < 330 ? 10 : 330;
            String request = stamp + ",\"id\":" + t + ",\"kind\":2";
            log.line("{\"type\":\"assistRequest\"," + request + ",\"rawLink\":true}");
            log.line("{\"type\":\"assistHistory\"," + request + ",\"fixNs\":"
                    + (ns - age * 1000000000L) + ",\"utcMs\":" + (utc - age * 1000) + "}");
            log.line("{\"type\":\"assistReply\"," + request + ",\"fixNs\":" + ns
                    + ",\"utcMs\":" + utc + ",\"writes\":2,\"skipped\":0}");
            log.line("{\"type\":\"assistEnd\"," + request + ",\"ack\":true}");
        }
        if (t % 10 == 0) {
            log.line("{\"type\":\"beat\"," + stamp + "}");
            log.checkpoint();
        }
    }

    public static void main(String[] args) throws IOException {
        File dir = new File(args[0]);
        int seconds = Integer.parseInt(args[1]);
        if (!dir.mkdir() || seconds < 1 || seconds > 48 * 3600) throw new IllegalArgumentException();
        Session log = new Session(dir, START_MS);
        log.line(START);
        log.checkpoint();
        Random random = new Random(7);
        for (int t = 1; t <= seconds; t++) second(log, random, t);
        log.line("{\"type\":\"stop\",\"bootNs\":" + seconds * 1000000000L + "}");
        log.complete();

        Session interrupted = new Session(dir, START_MS + 1000L * seconds);
        interrupted.line(START);
        interrupted.checkpoint();
        for (int t = 1; t <= 14; t++) second(interrupted, random, t);
        interrupted.abort(); // Only the first ten observations reached the disk.
    }
}
