// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.hardware.*;
import android.os.Handler;
import android.os.SystemClock;
import java.util.function.Consumer;

/** A single non-wake-up listener, independent of the lifetime of a GPS search. */
final class TrainMotion implements SensorEventListener2 {
    private static final int PERIOD_US = 20_000, LATENCY_US = 12_000_000;
    private final SensorManager manager;
    private final Consumer<Events.Row> output;
    private final Handler worker;
    private final RollingOutbox outbox;
    private final RollingDetector detector = new RollingDetector(SystemClock.elapsedRealtimeNanos());
    private boolean listening;
    private long until = Long.MAX_VALUE;
    private Runnable drained;
    private boolean flushed;
    private volatile String status = "Waiting for motion";
    private volatile long measuredMs, coveredMs;
    private volatile boolean unbuffered;

    TrainMotion(SensorManager manager, Handler worker, Consumer<Events.Row> output, RollingOutbox outbox) {
        this.outbox = outbox;
        this.manager = manager;
        this.worker = worker;
        this.output = output;
    }

    Events.Row start() {
        Events.Row info = Events.at("rollingStart").v("sinceNs", detector.since).v("periodUs", PERIOD_US)
                .v("latencyUs", LATENCY_US).v("blocks", RollingDetector.HISTORY).v("threshold", RollingDetector.THRESHOLD);
        try {
            Sensor sensor = manager.getDefaultSensor(Sensor.TYPE_ACCELEROMETER, false);
            if (sensor != null) {
                unbuffered = sensor.getFifoMaxEventCount() == 0;
                info.v("name", sensor.getName()).v("vendor", sensor.getVendor()).v("wakeUp", sensor.isWakeUpSensor())
                        .v("fifo", sensor.getFifoMaxEventCount()).v("reserved", sensor.getFifoReservedEventCount())
                        .v("minUs", sensor.getMinDelay()).v("mA", sensor.getPower()).v("resolution", sensor.getResolution());
                listening = !sensor.isWakeUpSensor() && manager.registerListener(this, sensor, PERIOD_US, LATENCY_US, worker);
            }
        } catch (RuntimeException e) {
            info.v("error", e.getClass().getSimpleName());
        }
        if (!listening) status = "Accelerometer unavailable";
        return info.v("listening", listening);
    }

    String status(long now) {
        long at = measuredMs;
        String label = status;
        if (at > 0) {
            long age = Math.max(0, now - at) / 1000;
            label = (age > 30 ? "Motion paused" : label) + " · " + age + " s ago";
        }
        long duration = now - detector.since / 1_000_000;
        if (duration >= 60000 && coveredMs > 0) label += " · " + (100 * coveredMs / duration) + "% covered";
        return label + (unbuffered ? " · No sensor buffer" : "");
    }

    @Override public void onSensorChanged(SensorEvent event) {
        if (!listening || event.timestamp > until) return;
        long before = detector.last, gaps = detector.gaps;
        float[] v = event.values;
        RollingDetector.Block b = detector.sample(event.timestamp, SystemClock.elapsedRealtimeNanos(),
                v[0], v[1], v[2], event.accuracy);
        if (detector.gaps != gaps) {
            status = "Motion gap";
            measuredMs = 0;
            output.accept(Events.at("rollingGap").v("lastNs", before).v("nextNs", event.timestamp));
        }
        if (b == null) return;
        status = b.label();
        coveredMs = detector.blocks * (RollingDetector.STEP / 1_000_000);
        measuredMs = (b.start + RollingDetector.STEP) / 1_000_000;
        if (outbox != null) outbox.offer(measuredMs, b.score);
        output.accept(Events.at("rolling").v("startNs", b.start).v("readyNs", b.ready)
                .v("samples", b.samples).v("maxGapNs", b.maxGap).v("accuracy", b.accuracy)
                .v("vibration", b.vibration).v("bounce", b.bounce).v("swing", b.swing)
                .v("score", b.score).v("mean", b.mean).v("direction", b.direction)
                .v("change", b.change ? b.direction : null));
    }

    @Override public void onAccuracyChanged(Sensor sensor, int accuracy) {}

    // Drain queued measurements through the stop time. A stalled driver must still permit a save.
    void finish(Runnable done) {
        until = SystemClock.elapsedRealtimeNanos();
        drained = done;
        try {
            if (listening && manager.flush(this)) {
                worker.postDelayed(done, 1500);
                return;
            }
        } catch (RuntimeException ignored) {}
        done.run();
    }

    @Override public void onFlushCompleted(Sensor sensor) {
        if (!listening || drained == null) return;
        flushed = true;
        drained.run();
    }

    Events.Row close() {
        if (drained != null) worker.removeCallbacks(drained);
        if (listening) {
            listening = false;
            try { manager.unregisterListener(this); } catch (RuntimeException ignored) {}
        }
        return Events.at("rollingEnd").v("untilNs", Math.min(until, SystemClock.elapsedRealtimeNanos()))
                .v("flushed", flushed).v("firstNs", detector.first).v("lastNs", detector.last)
                .v("samples", detector.samples).v("invalid", detector.invalid).v("partialSamples", detector.samples - detector.used)
                .v("gaps", detector.gaps).v("longestGapNs", detector.longestGap).v("blocks", detector.blocks);
    }
}
