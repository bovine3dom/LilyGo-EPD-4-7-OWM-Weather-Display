// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.app.*;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.location.*;
import android.os.*;
import java.io.File;
import java.io.IOException;
import java.util.concurrent.Executor;

/** Only an explicit start from the visible activity opens a recording. */
public final class Recorder extends Service {
    static final String START = "record", STOP = "stop", MARK = "mark", CHANNEL = "ride";
    private static final int NOTICE = 1;
    static final class Live {
        final long since = SystemClock.elapsedRealtime();
        final long wall = System.currentTimeMillis();
        volatile long rawAt, fixAt, skyAt, dataAt, clockAt;
        volatile int signals, epochs, freshEpochs, fixes, marks;

        boolean stalled(long now) {
            return dataAt != 0 && now - dataAt <= 4000 && now - clockAt > 4000;
        }
        volatile GnssStatus sky;
        volatile File file;
        volatile boolean registered, starting = true, stopping, finalized, enabled = true;
    }
    static volatile Live live;
    static volatile String problem;
    private Live state;
    private HandlerThread thread;
    private Handler worker;
    private LocationManager gps;
    private NotificationManager notices;
    private Session session;
    private boolean closed;
    private int beats, lastDiscontinuity;
    private long lastTimeNs;

    static NotificationChannel channel() {
        return new NotificationChannel(CHANNEL, "Recording", NotificationManager.IMPORTANCE_LOW);
    }

    private Notification notice() {
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class),
                PendingIntent.FLAG_IMMUTABLE);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, Recorder.class).setAction(STOP),
                PendingIntent.FLAG_IMMUTABLE);
        String raw = state.freshEpochs + " raw epochs";
        long now = SystemClock.elapsedRealtime();
        if (!state.starting && !state.registered) raw = "Raw timing unavailable";
        else if (!state.enabled) raw = "Location switched off";
        else if (state.stalled(now)) raw = "Receiver time stalled";
        else if (now - state.dataAt > 15000 && !state.starting)
            raw = state.epochs == 0 ? "Waiting for raw data" : "Raw data paused";
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.status)
                .setContentTitle("Rail Sidecar is recording").setContentIntent(open)
                .setContentText(raw + "  ·  " + state.fixes + " GPS fixes")
                .setWhen(state.wall).setUsesChronometer(true).setOnlyAlertOnce(true).setOngoing(true)
                .setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
                .setVisibility(Notification.VISIBILITY_PRIVATE)
                .addAction(new Notification.Action.Builder(null, "Stop & save", stop).build()).build();
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        String action = intent == null ? "" : intent.getAction();
        if (state != null) {
            if (STOP.equals(action) && !state.stopping) {
                state.stopping = true;
                worker.post(() -> close(null));
            } else if (MARK.equals(action) && !state.stopping) {
                Events.Row mark = Events.at("mark"); // button time, before any pending I/O
                worker.post(() -> write(() -> {
                    session.line(mark.v("number", ++state.marks).toString());
                    session.checkpoint();
                }));
            }
            return START_NOT_STICKY;
        }
        if (!START.equals(action)) {
            stopSelf();
            return START_NOT_STICKY;
        }
        problem = null;
        state = new Live();
        notices = getSystemService(NotificationManager.class);
        gps = getSystemService(LocationManager.class);
        try {
            notices.createNotificationChannel(channel());
            startForeground(NOTICE, notice(), ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION);
        } catch (RuntimeException e) {
            problem = "Open Rail Sidecar and allow precise location to record.";
            stopSelf();
            return START_NOT_STICKY;
        }
        live = state;
        thread = new HandlerThread("GNSS log");
        thread.start();
        worker = new Handler(thread.getLooper());
        worker.post(() -> write(this::begin));
        return START_NOT_STICKY;
    }

    private interface Operation { void run() throws IOException; }

    private void write(Operation op) {
        if (closed) return;
        try { op.run(); }
        catch (IOException e) { close("Storage error. Check free space and export the saved portion."); }
        catch (SecurityException e) { close("Recording stopped. Check precise location permission."); }
        catch (RuntimeException e) { close("Recording stopped. Check GPS and restart recording."); }
    }

    private void begin() throws IOException {
        state.enabled = gps.isProviderEnabled(LocationManager.GPS_PROVIDER);
        if (!state.enabled) {
            close("Switch on Location and try again.");
            return;
        }
        session = new Session(getFilesDir(), state.wall);
        state.file = session.file;
        session.line(Events.start(gps).toString());
        Executor receiver = command -> worker.post(command);
        LocationRequest request = new LocationRequest.Builder(1000)
                .setQuality(LocationRequest.QUALITY_HIGH_ACCURACY).setMaxUpdateDelayMillis(0).build();
        gps.requestLocationUpdates(LocationManager.GPS_PROVIDER, request, receiver, location);
        boolean skyOk = false, navOk = false;
        try { skyOk = gps.registerGnssStatusCallback(receiver, sky); }
        catch (UnsupportedOperationException ignored) {}
        boolean full = false;
        try {
            GnssMeasurementRequest raw = new GnssMeasurementRequest.Builder()
                    .setFullTracking(true).setIntervalMillis(1000).build();
            full = state.registered = gps.registerGnssMeasurementsCallback(raw, receiver, measurements);
        } catch (UnsupportedOperationException | IllegalArgumentException ignored) {}
        if (!state.registered) {
            try { state.registered = gps.registerGnssMeasurementsCallback(receiver, measurements); }
            catch (UnsupportedOperationException ignored) {}
        }
        try { navOk = gps.registerGnssNavigationMessageCallback(receiver, nav); }
        catch (UnsupportedOperationException ignored) {}
        session.line(Events.at("listeners").v("raw", state.registered).v("fullRequested", full)
                .v("sky", skyOk).v("nav", navOk).toString());
        session.checkpoint();
        state.starting = false;
        worker.postDelayed(heartbeat, 10000);
    }

    private Events.Row totals(String type) {
        return Events.at(type).v("epochs", state.epochs).v("freshEpochs", state.freshEpochs)
                .v("fixes", state.fixes).v("marks", state.marks)
                .v("uptimeMs", SystemClock.uptimeMillis()).v("enabled", state.enabled);
    }

    private final Runnable heartbeat = new Runnable() {
        @Override public void run() {
            write(() -> {
                if (!notices.areNotificationsEnabled()
                        || notices.getNotificationChannel(CHANNEL).getImportance() == NotificationManager.IMPORTANCE_NONE) {
                    close("Recording stopped. Enable recording notifications.");
                    return;
                }
                session.line(totals("beat").toString());
                session.checkpoint();
                if (beats++ % 3 == 0) notices.notify(NOTICE, notice());
                worker.postDelayed(this, 10000);
            });
        }
    };

    private final LocationListener location = new LocationListener() {
        @Override public void onLocationChanged(Location f) {
            write(() -> {
                session.line(Events.fix(f).toString());
                state.fixes++;
                state.fixAt = f.getElapsedRealtimeNanos() / 1000000;
            });
        }
        @Override public void onProviderDisabled(String provider) { provider(false); }
        @Override public void onProviderEnabled(String provider) { provider(true); }
        private void provider(boolean on) {
            write(() -> {
                state.enabled = on;
                session.line(totals("provider").toString());
                notices.notify(NOTICE, notice());
            });
        }
    };
    private final GnssMeasurementsEvent.Callback measurements = new GnssMeasurementsEvent.Callback() {
        @Override public void onGnssMeasurementsReceived(GnssMeasurementsEvent e) {
            write(() -> {
                session.line(Events.raw(e).toString());
                state.signals = e.getMeasurements().size();
                state.rawAt = SystemClock.elapsedRealtime();
                if (state.signals > 0) {
                    // Keep every callback in the file. Count a frozen receiver clock only once.
                    GnssClock clock = e.getClock();
                    long time = clock.getTimeNanos();
                    int serial = clock.getHardwareClockDiscontinuityCount();
                    if (state.epochs == 0 || time != lastTimeNs || serial != lastDiscontinuity) {
                        state.freshEpochs++;
                        state.clockAt = state.rawAt;
                        lastTimeNs = time;
                        lastDiscontinuity = serial;
                    }
                    state.epochs++;
                    state.dataAt = state.rawAt;
                }
            });
        }
    };
    private final GnssStatus.Callback sky = new GnssStatus.Callback() {
        @Override public void onSatelliteStatusChanged(GnssStatus s) {
            write(() -> {
                session.line(Events.sky(s).toString());
                state.sky = s;
                state.skyAt = SystemClock.elapsedRealtime();
            });
        }
        @Override public void onStarted() { write(() -> session.line(Events.at("engineOn").toString())); }
        @Override public void onStopped() { write(() -> session.line(Events.at("engineOff").toString())); }
    };
    private final GnssNavigationMessage.Callback nav = new GnssNavigationMessage.Callback() {
        @Override public void onGnssNavigationMessageReceived(GnssNavigationMessage m) {
            write(() -> session.line(Events.nav(m).toString()));
        }
    };

    private void close(String error) {
        if (closed) return;
        state.stopping = closed = true;
        worker.removeCallbacks(heartbeat);
        // Publish the file before any binder call that waits for receiver shutdown.
        if (session != null) {
            try {
                if (error == null) {
                    session.line(totals("stop").toString());
                    session.complete();
                } else session.abort();
            } catch (IOException e) {
                session.abort();
                error = "Storage error. Export the saved portion.";
            }
        }
        problem = error;
        state.finalized = true;
        try { gps.unregisterGnssMeasurementsCallback(measurements); } catch (RuntimeException ignored) {}
        try { gps.unregisterGnssNavigationMessageCallback(nav); } catch (RuntimeException ignored) {}
        try { gps.unregisterGnssStatusCallback(sky); } catch (RuntimeException ignored) {}
        try { gps.removeUpdates(location); } catch (RuntimeException ignored) {}
        stopForeground(STOP_FOREGROUND_REMOVE);
        stopSelf();
        thread.quitSafely();
    }

    @Override public void onDestroy() {
        if (worker != null) worker.post(() -> close(null));
        if (live == state) live = null;
        super.onDestroy();
    }
}
