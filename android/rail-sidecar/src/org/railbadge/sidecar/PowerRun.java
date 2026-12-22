// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.util.Locale;

/** A counter reading belongs to both adjacent phases. All times are elapsed milliseconds. */
final class PowerRun {
    static final String PHONE = "ABBA", LINK = "BCDDCB";
    static final long HOUR = 3_600_000L, SETTLE = 600_000L;
    final String plan;
    final long[] at, covered;
    final int[] charge;
    final double[] badge;
    int phase = -1;
    long screenMs, lastBlock;
    boolean interrupted, saverChanged, thinDelivery;

    PowerRun(boolean linked) {
        plan = linked ? LINK : PHONE;
        int n = plan.length();
        at = new long[n+1]; charge = new int[n+1]; covered = new long[n]; badge = new double[n];
    }

    static String label(char mode) {
        switch (mode) {
            case 'A': return "Motion off";
            case 'B': return "Train motion";
            case 'C': return "Send every 120 s";
            default: return "Send every 60 s";
        }
    }
    boolean done() { return phase == plan.length(); }
    boolean measuring() { return phase >= 0 && !done(); }
    void boundary(long ms, int uah) {
        if (done() || (phase >= 0 && ms <= at[phase])) throw new IllegalStateException();
        at[++phase] = ms;
        charge[phase] = uah;
    }
    // FIFO delivery can cross a boundary. Credit the measurement interval, including a late flush.
    void block(long start) {
        long end = start + 3000, from = Math.max(lastBlock, start);
        lastBlock = Math.max(end, lastBlock);
        for (int i = Math.min(phase, covered.length-1); i >= 0; --i) {
            long until = i < phase ? at[i+1] : end;
            if (from >= until) break;
            if (plan.charAt(i) != 'A') covered[i] += Math.max(0, Math.min(end, until) - Math.max(from, at[i]));
            if (from >= at[i]) break;
        }
    }
    double rate(int i) {
        int a = charge[i], b = charge[i+1];
        return a > b && b > 0 ? 3600.0 * (a-b) / (at[i+1]-at[i]) : Double.NaN;
    }
    private double mean(int i, boolean device) {
        int j = plan.length()-1-i;
        return device ? (badge[i]+badge[j])/2 : (rate(i)+rate(j))/2;
    }
    private String comparison(boolean device) {
        double a = mean(0, device), b = mean(1, device);
        if (!Double.isFinite(a+b) || a <= 0 || b <= 0) return "Check charge readings";
        if (plan.equals(PHONE)) {
            double first = rate(1)-rate(0), last = rate(2)-rate(3);
            return String.format(Locale.ROOT, "Off %.1f · On %.1f mA\nChange %+.1f mA (%+.1f, %+.1f)", a, b, b-a, first, last);
        }
        double c = mean(2, device);
        if (!(c > 0)) return "Check charge readings";
        return String.format(Locale.ROOT, "120 s %+.1f · 60 s %+.1f mA", b-a, c-a);
    }
    String summary(String reason) {
        if (!done()) return "Partial · " + reason + "\n" + Math.max(phase, 0) + " / " + plan.length() + " phases";
        long motion = 0, measured = 0;
        for (int i=0; i<phase; ++i) if (plan.charAt(i) != 'A') {
            motion += at[i+1]-at[i]; measured += covered[i];
        }
        String coverage = String.format(Locale.ROOT, "%.1f%% motion coverage", 100.0*measured/motion);
        if (measured*10 < motion*9) coverage += " · Check gaps";
        String note = screenMs > 0 || interrupted ? "Screen activity" : saverChanged ? "Battery saver changed" : null;
        if (note != null) return note + " · Repeat test\n" + coverage;
        if (plan.equals(PHONE)) return comparison(false) + "\n" + coverage;
        return (thinDelivery ? "Check missing transfers\n" : "") + "Phone · " + comparison(false)
                + "\nBadge · " + comparison(true) + "\n" + coverage;
    }
}
