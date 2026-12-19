// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.hardware.*;
import android.location.*;
import android.os.*;
import java.util.function.Consumer;

/** Optional sensors on the writer thread. Motion can span a search or a whole recording. */
final class SearchSensors implements SensorEventListener {
    private static final String PROVIDER = LocationManager.NETWORK_PROVIDER;
    private static final int PERIOD_US = 40_000;
    private final long id, until;
    private final SensorManager sensors;
    private final Consumer<Events.Row> log;
    private CancellationSignal lookup;
    private Consumer<Location> deliver;
    private long requestNs;
    private boolean listening;

    SearchSensors(long id, long until, SensorManager sensors, Consumer<Events.Row> log) {
        this.id = id;
        this.until = until;
        this.sensors = sensors;
        this.log = log;
    }

    private static Events.Row network(long id, String path, long start, String result, Location location) {
        Events.Row row = location == null ? Events.at("networkLocation")
                : Events.position("networkLocation", location).v("provider", location.getProvider());
        return row.v("id", id).v("path", path).v("requestNs", start)
                .v("result", location == null ? result : "fix");
    }

    static Events.Row cache(long id, LocationManager manager, Consumer<Location> deliver) {
        long start = SystemClock.elapsedRealtimeNanos();
        try {
            if (!manager.hasProvider(PROVIDER)) return network(id, "cache", start, "missing", null);
            Location saved = manager.getLastKnownLocation(PROVIDER);
            if (saved != null) deliver.accept(saved);
            return network(id, "cache", start, "empty", saved);
        } catch (RuntimeException e) {
            return network(id, "cache", start, "error", null);
        }
    }

    void request(LocationManager manager, Handler worker, Consumer<Location> deliver) {
        this.deliver = deliver;
        requestNs = SystemClock.elapsedRealtimeNanos();
        try {
            if (!manager.hasProvider(PROVIDER)) { result("missing", null); return; }
            if (!manager.isProviderEnabled(PROVIDER)) { result("disabled", null); return; }
            long remaining = until - SystemClock.elapsedRealtime();
            if (remaining <= 0) { result("expired", null); return; }
            lookup = new CancellationSignal();
            LocationRequest request = new LocationRequest.Builder(0).setDurationMillis(remaining).build();
            manager.getCurrentLocation(PROVIDER, request, lookup, worker::post, f -> {
                if (lookup != null) result("empty", f);
            });
        } catch (RuntimeException e) { result("error", null); }
    }

    private void result(String status, Location f) {
        lookup = null;
        log.accept(network(id, "current", requestNs, status, f));
        if (f != null) deliver.accept(f);
    }

    private boolean register(int type, Handler worker) {
        try {
            Sensor sensor = sensors.getDefaultSensor(type);
            return sensor != null && sensors.registerListener(this, sensor, PERIOD_US, worker);
        } catch (RuntimeException e) { return false; }
    }

    boolean listen(Handler worker) {
        listening = true;
        boolean gyro = register(Sensor.TYPE_GYROSCOPE, worker);
        boolean gravity = register(Sensor.TYPE_GRAVITY, worker);
        boolean accel = register(Sensor.TYPE_ACCELEROMETER, worker);
        log.accept(Events.at("motionStart").v("id", id).v("periodUs", PERIOD_US)
                .v("gyro", gyro).v("gravity", gravity).v("accel", accel));
        return gyro || gravity || accel;
    }

    @Override public void onSensorChanged(SensorEvent event) {
        if (!listening || SystemClock.elapsedRealtime() >= until) return;
        String name;
        switch (event.sensor.getType()) {
            case Sensor.TYPE_GYROSCOPE: name = "gyro"; break;
            case Sensor.TYPE_GRAVITY: name = "gravity"; break;
            case Sensor.TYPE_ACCELEROMETER: name = "accel"; break;
            default: return;
        }
        // Android reuses this vector. Keep capture and delivery clocks separate.
        log.accept(Events.at("motion").v("id", id).v("sensor", name).v("elapsedNs", event.timestamp)
                .v("accuracy", event.accuracy).v("x", event.values[0]).v("y", event.values[1]).v("z", event.values[2]));
    }
    @Override public void onAccuracyChanged(Sensor sensor, int accuracy) {}

    Events.Row stopMotion() {
        listening = false;
        try { sensors.unregisterListener(this); } catch (RuntimeException ignored) {}
        return Events.at("motionEnd").v("id", id);
    }

    void close() {
        if (listening) log.accept(stopMotion());
        if (lookup != null) {
            try { lookup.cancel(); } catch (RuntimeException ignored) {}
            result("cancelled", null);
        }
    }
}
