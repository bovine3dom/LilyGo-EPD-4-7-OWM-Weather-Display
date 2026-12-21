// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.util.Arrays;

/** Accelerometer only. All bins and breaks follow measurement time, including FIFO delivery. */
final class RollingDetector {
    static final long BIN = 250_000_000L, STEP = 12 * BIN, MAX_GAP = 100_000_000L;
    static final int HISTORY = 7;
    static final double THRESHOLD = .3;

    static final class Block {
        final long start, ready, maxGap;
        final int samples, accuracy, direction;
        final double vibration, bounce, swing, score, mean;
        final boolean change;

        Block(RollingDetector d, long receipt, double b, double h) {
            start = d.start;
            ready = receipt;
            maxGap = d.maxGap;
            samples = d.count;
            accuracy = d.accuracy;
            vibration = Math.sqrt(.5 * d.power / (samples - 1));
            bounce = b;
            swing = h;
            // Rotation changes the vector much more than its magnitude. Downweight handling.
            double ratio = Math.log(Math.max(b / (.1 + h), .00001) / .15);
            score = Math.max(-1, Math.min(1, ratio)) / (1 + (h / .6) * (h / .6));
            d.history[d.run++ % HISTORY] = score;
            double total = 0;
            for (double value : d.history) total += value;
            mean = d.run < HISTORY ? Double.NaN : total / HISTORY;
            direction = mean > THRESHOLD ? 1 : mean < -THRESHOLD ? -1 : 0;
            change = direction != 0 && d.state != 0 && direction != d.state;
            if (direction != 0) d.state = direction;
        }

        String label() {
            return direction > 0 ? "Rolling" : direction < 0 ? "Quiet" : Double.isNaN(mean) ? "Sampling motion" : "Motion unclear";
        }
    }

    private final double[] x = new double[12], y = new double[12], z = new double[12], norm = new double[12];
    private final int[] n = new int[12];
    private final double[] bounce = new double[11], swing = new double[11], history = new double[HISTORY];
    private long start, maxGap;
    private int count, run, state, accuracy;
    private double px, py, pz, power;
    final long since;
    long first, last, longestGap, samples, invalid, gaps, blocks, used;

    RollingDetector(long since) { this.since = since; }

    private void reset(long t) {
        start = t;
        count = 0;
        power = 0;
        accuracy = Integer.MAX_VALUE;
        maxGap = 0;
        Arrays.fill(n, 0);
        Arrays.fill(x, 0);
        Arrays.fill(y, 0);
        Arrays.fill(z, 0);
        Arrays.fill(norm, 0);
    }

    private static double square(double a) { return a * a; }

    private Block finish(long ready) {
        // MAX_GAP is less than BIN, so every bin in a complete block has samples.
        for (int i = 0; i < n.length; ++i) {
            x[i] /= n[i];
            y[i] /= n[i];
            z[i] /= n[i];
            norm[i] /= n[i];
            if (i == 0) continue;
            bounce[i-1] = Math.abs(norm[i] - norm[i-1]);
            swing[i-1] = Math.sqrt(square(x[i] - x[i-1]) + square(y[i] - y[i-1]) + square(z[i] - z[i-1]));
        }
        Arrays.sort(bounce);
        Arrays.sort(swing);
        ++blocks;
        used += count;
        return new Block(this, ready, bounce[5], swing[5]);
    }

    Block sample(long t, long receipt, double a, double b, double c, int quality) {
        if (t <= last || t < since || !Double.isFinite(a) || !Double.isFinite(b) || !Double.isFinite(c)) {
            ++invalid;
            return null;
        }
        Block result = null;
        if (samples++ == 0) {
            first = t;
            reset(t);
        } else if (t - last > MAX_GAP) {
            ++gaps;
            longestGap = Math.max(longestGap, t - last);
            run = state = 0;
            reset(t);
        } else {
            maxGap = Math.max(maxGap, t - last);
            if (t >= start + STEP) {
                result = finish(Math.max(t, receipt));
                reset(start + STEP);
            }
        }
        int i = (int)((t - start) / BIN);
        ++n[i];
        x[i] += a;
        y[i] += b;
        z[i] += c;
        norm[i] += Math.sqrt(a*a + b*b + c*c);
        accuracy = Math.min(accuracy, quality);
        if (count++ > 0) power += square(a - px) + square(b - py) + square(c - pz);
        px = a;
        py = b;
        pz = c;
        last = t;
        return result;
    }
}
