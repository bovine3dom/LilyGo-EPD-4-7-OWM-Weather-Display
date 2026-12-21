// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import java.io.*;

/** Feed the production detector from a host replay. Each record is >qqddd, in sensor order. */
public final class RollingProbe {
    public static void main(String[] args) throws IOException {
        DataInputStream input = new DataInputStream(new BufferedInputStream(System.in));
        RollingDetector d = new RollingDetector(1);
        while (true) {
            long t;
            try { t = input.readLong(); } catch (EOFException e) { break; }
            RollingDetector.Block b = d.sample(t, input.readLong(), input.readDouble(), input.readDouble(), input.readDouble(), 3);
            if (b == null) continue;
            assert b.accuracy == 3 && b.maxGap <= RollingDetector.MAX_GAP && b.samples > 0;
            System.out.println(b.start + " " + b.ready + " " + b.vibration + " " + b.bounce + " " + b.swing
                    + " " + b.score + " " + b.mean + " " + (b.change ? b.direction : 0));
        }
        System.err.println(d.samples + " " + d.invalid + " " + d.gaps + " " + d.blocks + " " + d.used);
    }
}
