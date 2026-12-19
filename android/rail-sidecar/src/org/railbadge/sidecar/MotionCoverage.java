// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.util.Locale;

/** Live check of sensor overlap. The journal keeps every callback independently. */
final class MotionCoverage {
    // Match the break between integrals in phone_sensors.py. Callback time
    // can lag the measurement by seconds when the phone batches samples.
    private static final long GAP_NS = 3_000_000_000L;
    private static final class Stream {
        long start;
        volatile long last;
        volatile boolean registered;
        void sample(long ns) {
            if (ns <= last) return;
            if (last == 0 || ns - last >= GAP_NS) start = ns;
            last = ns;
        }
    }

    private final Stream gyro = new Stream(), gravity = new Stream();
    private volatile long coveredNs;
    private volatile boolean started;

    void start(boolean gyroscope, boolean vertical) {
        gyro.registered = gyroscope;
        gravity.registered = vertical;
        started = true;
    }

    // One writer, on the journal worker. Count only the intersection of
    // consecutive intervals. The other sensor can arrive in an entire batch.
    void sample(String name, long ns) {
        long before = Math.min(gyro.last, gravity.last);
        if ("gyro".equals(name)) gyro.sample(ns);
        else if ("gravity".equals(name)) gravity.sample(ns);
        else return;
        long from = Math.max(before, Math.max(gyro.start, gravity.start));
        coveredNs += Math.max(0, Math.min(gyro.last, gravity.last) - from);
    }

    long millis() { return coveredNs / 1_000_000; }

    String status(long nowMs) {
        if (!started) return "Starting motion";
        if (!gyro.registered && !gravity.registered) return "Motion unavailable";
        if (!gyro.registered) return "Gyro unavailable";
        if (!gravity.registered) return "Gravity unavailable";
        long limit = nowMs * 1_000_000 - GAP_NS;
        boolean g = gyro.last > 0 && gyro.last > limit;
        boolean v = gravity.last > 0 && gravity.last > limit;
        if (!g && !v) return coveredNs == 0 ? "Waiting for motion" : "Motion paused";
        if (!g) return "Gyro paused";
        if (!v) return "Gravity paused";
        long seconds = coveredNs / 1_000_000_000;
        return String.format(Locale.ROOT, "Gyro + gravity %02d:%02d:%02d", seconds/3600, seconds/60%60, seconds%60);
    }
}
