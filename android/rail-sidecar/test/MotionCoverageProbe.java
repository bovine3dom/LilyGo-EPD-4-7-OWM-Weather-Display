// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

public final class MotionCoverageProbe {
    public static void main(String[] args) {
        MotionCoverage check = new MotionCoverage();
        check.start(true, false);
        check.sample("gyro", 1_000_000_000L);
        check.sample("accel", 1_100_000_000L);
        assert check.millis() == 0 && check.status(1100).equals("Gravity unavailable");
        check = new MotionCoverage();
        check.start(true, true);
        for (long i = 0; i <= 50; i++) check.sample("gyro", (1000 + 40*i)*1_000_000);
        for (long i = 0; i <= 50; i++) check.sample("gravity", (1010 + 40*i)*1_000_000);
        assert check.millis() == 1990;
        assert check.status(3200).equals("Gyro + gravity 00:00:01");
        check.sample("gravity", 2_000_000_000L);
        check.sample("gyro", 3_000_000_000L);
        assert check.millis() == 1990;
        check.sample("gravity", 5_000_000_000L);
        check.sample("gravity", 6_000_000_000L);
        assert check.status(6100).equals("Gyro paused");
        check.sample("gyro", 6_000_000_000L);
        assert check.millis() == 1990;
        check.sample("gyro", 7_000_000_000L);
        check.sample("gravity", 7_010_000_000L);
        assert check.millis() == 2990;
        assert check.status(12000).equals("Motion paused");
        check.sample("gyro", 25_100_000_000L);
        check.sample("gravity", 25_300_000_000L);
        check.sample("gyro", 25_400_000_000L);
        check.sample("gravity", 25_500_000_000L);
        assert check.millis() == 3090;
    }
}
