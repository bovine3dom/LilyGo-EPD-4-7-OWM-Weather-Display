// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.app.AlarmManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.location.Location;
import android.os.BatteryManager;
import android.os.PowerManager;
import android.os.SystemClock;

/** A probe substitutes an inexact local alarm for a request from the badge. */
final class FixTrial {
    static final int WINDOW_MS = 15_000, SPACING_MS = 600_000, LIMIT = 72;
    static final String REQUEST = "probe";
    private final BatteryManager battery;
    private final PowerManager power;
    private final PowerManager.WakeLock awake;
    private final AlarmManager alarms;
    private final PendingIntent wake;
    private final Recorder.Live live;
    private long startedNs;
    private boolean useful;

    FixTrial(Context app, Recorder.Live state) {
        live = state;
        battery = app.getSystemService(BatteryManager.class);
        power = app.getSystemService(PowerManager.class);
        awake = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "RailSidecar:sample");
        awake.setReferenceCounted(false);
        alarms = app.getSystemService(AlarmManager.class);
        Intent intent = new Intent(app, Recorder.class).setAction(REQUEST);
        wake = PendingIntent.getService(app, 2, intent, PendingIntent.FLAG_IMMUTABLE);
    }

    boolean due() {
        return !live.stopping && (live.attempts == 0 || (live.nextAt != 0
                && SystemClock.elapsedRealtime() >= live.nextAt));
    }

    void acquire() {
        // Bound the CPU hold separately from the platform location request.
        awake.acquire(WINDOW_MS + 5_000);
    }

    private void release() {
        if (awake.isHeld()) awake.release();
    }

    private Events.Row sample(String type) {
        Events.Row r = Events.at(type).v("number", live.attempts)
                .v("charging", battery.isCharging()).v("interactive", power.isInteractive())
                .v("saver", power.isPowerSaveMode());
        int charge = battery.getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER);
        int pct = battery.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
        if (charge != Integer.MIN_VALUE) r.v("chargeUah", charge);
        if (pct >= 0 && pct <= 100) r.v("batteryPct", pct);
        return r;
    }

    Events.Row start() {
        live.attempts++;
        live.nextAt = 0;
        useful = false;
        Events.Row r = sample("windowStart");
        startedNs = SystemClock.elapsedRealtimeNanos();
        return r.v("requestNs", startedNs);
    }

    boolean fresh(Location f) {
        long age = f.getElapsedRealtimeNanos() - startedNs;
        if (f.isMock() || age < 0 || age >= WINDOW_MS * 1_000_000L
                || SystemClock.elapsedRealtimeNanos() - startedNs >= WINDOW_MS * 1_000_000L) return false;
        if (!useful && f.hasAccuracy() && f.getAccuracy() > 0 && f.getAccuracy() <= 100) {
            live.useful++;
            useful = true;
        }
        return true;
    }

    Events.Row finish() {
        return sample("windowEnd").v("within100m", useful);
    }

    void rest() {
        long next = (startedNs + 999_999) / 1_000_000 + SPACING_MS;
        alarms.setAndAllowWhileIdle(AlarmManager.ELAPSED_REALTIME_WAKEUP, next, wake);
        live.nextAt = next;
        release();
    }

    void stop() {
        try { alarms.cancel(wake); } finally { release(); }
    }
}
