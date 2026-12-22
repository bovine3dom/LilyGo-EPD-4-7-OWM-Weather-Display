// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.app.AlarmManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.hardware.SensorManager;
import android.os.*;
import java.io.IOException;

/** Runs on the recording thread. The badge owns the clock for a linked test. */
final class Overnight {
    static final String STEP = "org.railbadge.sidecar.NIGHT_STEP", RESULTS = "batteryResults";
    private final Recorder service;
    private final Recorder.Live live;
    private final Handler worker;
    private final Session session;
    private final PowerRun run;
    private final AlarmManager alarms;
    private final PendingIntent wake;
    private final PowerManager power;
    private final PowerManager.WakeLock transition;
    private final BatteryManager battery;
    private boolean draining, settling, saver;
    private long litAt = -1;
    private int badgeMah;
    private String reason = "Stopped";
    private final Runnable timer;

    Overnight(Recorder service, Recorder.Live live, Handler worker, Session session) {
        this.service = service;
        this.live = live;
        this.worker = worker;
        this.session = session;
        run = new PowerRun(live.linkedTest);
        alarms = service.getSystemService(AlarmManager.class);
        battery = service.getSystemService(BatteryManager.class);
        power = service.getSystemService(PowerManager.class);
        transition = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "RailSidecar:boundary");
        transition.setReferenceCounted(false);
        // Dispatch directly to the live writer. The alarm holds the CPU through onReceive.
        wake = PendingIntent.getBroadcast(service, 3, new Intent(STEP).setPackage(service.getPackageName()),
                PendingIntent.FLAG_IMMUTABLE);
        timer = () -> service.write(this::tick);
    }

    static String check(Context context, boolean starting) {
        Intent status = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (status == null || status.getIntExtra(BatteryManager.EXTRA_PLUGGED, -1) != 0) return "Unplug the phone";
        int pct = context.getSystemService(BatteryManager.class).getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
        int minimum = starting ? 30 : 16;
        if (pct < minimum || pct > 100) return "Charge the phone to at least 30%";
        return null;
    }

    void start() throws IOException {
        String warning = check(service, true);
        if (warning != null) { stop(warning); return; }
        if (live.linkedTest) {
            schedule("Tap Sync clock on the badge", PowerRun.SETTLE);
        } else if (power.isInteractive()) {
            schedule("Lock the screen to begin", PowerRun.SETTLE);
        } else settle();
    }
    private void settle() throws IOException {
        settling = true;
        schedule("Settling · Leave screen locked", PowerRun.SETTLE);
    }
    private void schedule(String text, long delay) throws IOException {
        live.nightStatus = text;
        live.nextAt = SystemClock.elapsedRealtime() + delay;
        alarms.setAndAllowWhileIdle(AlarmManager.ELAPSED_REALTIME_WAKEUP, live.nextAt, wake);
        // A handler can run first while the CPU is already awake. Both paths check the same deadline.
        worker.removeCallbacks(timer);
        worker.postDelayed(timer, delay);
        session.checkpoint();
        service.nightUpdate();
        release();
    }
    private void release() { if (transition.isHeld()) transition.release(); }
    void shutdown() {
        worker.removeCallbacks(timer);
        try { alarms.cancel(wake); } finally { release(); }
    }
    void stop(String why) {
        if (live.stopping) return;
        if (live.train != null) transition.acquire(5000);
        reason = why;
        live.stopping = true;
        service.finishRecording();
    }
    Events.Row result() {
        return Events.at("nightEnd").v("reason", run.done() ? "Complete" : reason)
                .v("phases", Math.max(0, run.phase)).v("screenMs", run.screenMs)
                .v("saverChanged", run.saverChanged).v("summary", run.summary(reason));
    }
    void block(long startNs) { run.block(startNs / 1_000_000L); }
    void edge(String action) throws IOException {
        if (live.stopping) return;
        if (Intent.ACTION_POWER_CONNECTED.equals(action)) { stop("Charger connected"); return; }
        if (Intent.ACTION_BATTERY_LOW.equals(action)) { stop("Low battery"); return; }
        if (run.measuring() && PowerManager.ACTION_POWER_SAVE_MODE_CHANGED.equals(action)) run.saverChanged = true;
        if (Intent.ACTION_SCREEN_OFF.equals(action)) {
            if (litAt >= 0) { run.screenMs += SystemClock.elapsedRealtime()-litAt; litAt = -1; }
            if (!live.linkedTest && run.phase < 0 && !settling) settle();
        } else if (Intent.ACTION_SCREEN_ON.equals(action) && run.measuring()) {
            if (litAt < 0) litAt = SystemClock.elapsedRealtime();
            run.interrupted = true;
        }
        tick();
    }
    void tick() throws IOException {
        long now = SystemClock.elapsedRealtime();
        if (draining || live.stopping || now < live.nextAt) return;
        if (live.linkedTest) { stop(live.nightId < 0 ? "Sync clock timed out" : "Badge timeout"); return; }
        if (!settling || (run.phase < 0 && power.isInteractive())) { stop("Lock the screen"); return; }
        if (now-live.nextAt > PowerRun.HOUR) { stop("Android delayed the alarm"); return; }
        transition.acquire(5000);
        if (live.train != null && run.plan.charAt(run.phase+1) == 'A') {
            draining = true;
            live.train.finish(() -> service.write(() -> {
                if (live.stopping) return;
                session.line(live.train.close().toString());
                live.train = null;
                draining = false;
                boundary(null);
            }));
        } else boundary(null);
    }
    void badge(AssistPacket request) throws IOException {
        if (!live.linkedTest || live.stopping) return;
        if (request.canStartNight && live.nightId < 0) {
            live.nightId = Integer.toUnsignedLong(request.id);
            session.line(Events.at("nightSync").v("run", live.nightId).toString());
            schedule("Badge ready · Lock the screen", 15*60000);
        } else if (request.night != null && request.night.run == live.nightId && request.night.index > run.phase) {
            if (request.night.index != run.phase+1) { stop("Missing badge reading"); return; }
            transition.acquire(5000);
            boundary(request.night);
        }
    }
    private void boundary(AssistPacket.Night mark) throws IOException {
        String warning = check(service, false);
        if (warning != null) { stop(warning); return; }
        Events.Row row = Events.at("nightBoundary");
        long now = row.optLong("bootNs")/1_000_000L;
        boolean lit = power.isInteractive();
        if (lit) { run.interrupted = true; if (litAt < 0) litAt = now; }
        if (run.measuring() && power.isPowerSaveMode() != saver) run.saverChanged = true;
        saver = power.isPowerSaveMode();
        if (battery.isCharging()) { stop("Charger connected"); return; }
        int uah = battery.getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER);
        run.boundary(now, uah);
        if (uah > 0) row.v("chargeUah", uah);
        row.v("index", run.phase).v("uptimeMs", SystemClock.uptimeMillis())
                .v("batteryPct", battery.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY))
                .v("screenMs", run.screenMs + (litAt < 0 ? 0 : now-litAt)).v("interactive", lit)
                .v("saver", saver).v("charging", false);
        if (mark != null) {
            int used = run.phase > 0 ? badgeMah - mark.remaining : 0;
            badgeMah = mark.remaining;
            row.v("run", mark.run).v("badgeMah", badgeMah).v("badgeUsedMah", used)
                    .v("badgeSeconds", mark.seconds).v("polls", mark.polls).v("replies", mark.replies)
                    .v("withMotion", mark.withMotion);
            if (run.phase > 0) {
                run.badge[run.phase-1] = used > 0 ? 3600.0*used/mark.seconds : Double.NaN;
                int expected = "BCD".indexOf(run.plan.charAt(run.phase-1))*20;
                if (mark.withMotion < expected) run.thinDelivery = true;
            }
        } else row.v("lateMs", now-live.nextAt);
        session.line(row.toString());
        if (run.done()) { stop("Complete"); return; }
        char mode = run.plan.charAt(run.phase);
        if (mode != 'A' && live.train == null) {
            live.train = new TrainMotion(service.getSystemService(SensorManager.class), worker, service::rolling, live.rolling);
            Events.Row sensor = live.train.start();
            session.line(sensor.toString());
            if (!sensor.optBoolean("listening")) { stop("Accelerometer unavailable"); return; }
        }
        schedule((run.phase+1) + " / " + run.plan.length() + " · " + PowerRun.label(mode), PowerRun.HOUR);
    }
}
