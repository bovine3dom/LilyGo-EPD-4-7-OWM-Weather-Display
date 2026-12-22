// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.app.*;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.ServiceInfo;
import android.hardware.SensorManager;
import android.location.*;
import android.os.*;
import java.io.File;
import java.io.IOException;
import java.util.concurrent.Executor;

/** Only an explicit start from the visible activity opens a recording. */
public final class Recorder extends Service {
    static final String START = "record", TEST = "test", BURSTS = "bursts", STOP = "stop", MARK = "mark", CHANNEL = "ride";
    static final String NIGHT = "overnight", LINK_TEST = "overnightBadge";
    static final String MONITOR = "trainMotion", SHARE_ROLLING = "shareRolling";
    static final String NETWORK = "networkTrial", MOTION = "motionTrial", CONTINUOUS_MOTION = "continuousMotion";
    // Assist IDs are unsigned 32-bit numbers. This stream belongs to the log.
    private static final long JOURNEY = -1;
    private static final int NOTICE = 1;
    static final class Live {
        final boolean trial, bursts, network, motion, continuousMotion, monitor, night, linkedTest;
        volatile long nightId = -1;
        volatile String nightStatus = "Opening battery log…";
        volatile TrainMotion train;
        final RollingOutbox rolling;
        String monitorStatus(long now) {
            TrainMotion sensor = train;
            return sensor == null ? "Starting motion…" : sensor.status(now);
        }
        Live(Intent command) {
            linkedTest = LINK_TEST.equals(command.getAction());
            night = linkedTest || NIGHT.equals(command.getAction());
            trial = TEST.equals(command.getAction());
            bursts = BURSTS.equals(command.getAction());
            if (night) {
                network = monitor = continuousMotion = motion = false;
                rolling = linkedTest ? new RollingOutbox() : null;
                return;
            }
            network = !trial && command.getBooleanExtra(NETWORK, false);
            monitor = !trial && command.getBooleanExtra(MONITOR, false);
            rolling = monitor && command.getBooleanExtra(SHARE_ROLLING, false) && Assist.running && !Assist.pairing
                    ? new RollingOutbox() : null;
            continuousMotion = !trial && !monitor && command.getBooleanExtra(CONTINUOUS_MOTION, false);
            motion = continuousMotion || (!trial && !monitor && command.getBooleanExtra(MOTION, false));
        }
        final MotionCoverage coverage = new MotionCoverage();
        volatile int networkFixes, motionSamples;
        volatile boolean sampling;
        volatile long nextAt;
        volatile int attempts, useful;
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
    private static volatile Recorder journal;

    // Assist owns the main looper. Keep the event clock from that looper and
    // serialize all file access through the same writer as the GNSS callbacks.
    static void link(Events.Row row) {
        Recorder r = journal;
        if (r == null || r.state.stopping) return;
        String line = row.toString();
        r.worker.post(() -> r.write(() -> {
            r.session.line(line);
            String type = row.optString("type");
            if ("assistEnd".equals(type) || "assistScanFailed".equals(type) ||
                    ("assistTransport".equals(type) && !row.has("id"))) r.session.checkpoint();
        }));
    }

    static boolean isStart(String action) {
        return START.equals(action) || TEST.equals(action) || BURSTS.equals(action)
                || NIGHT.equals(action) || LINK_TEST.equals(action);
    }

    static void nightReading(Live monitor, AssistPacket request) {
        Recorder r = journal;
        if (r != null && r.state == monitor && monitor.linkedTest && !monitor.stopping)
            r.worker.post(() -> r.write(() -> r.night.badge(request)));
    }

    // Cache reads also cover a GPS budget pause or an immediate GPS reply.
    private final java.util.HashSet<Long> networkTimes = new java.util.HashSet<>();
    private SearchSensors sensors;
    private PowerManager.WakeLock motionLock;
    static boolean wantsNetwork() {
        Recorder r = journal;
        return r != null && r.state.network && !r.state.stopping;
    }
    static void networkReport(Events.Row row) {
        Recorder r = journal;
        if (r == null || !r.state.network || r.state.stopping) return;
        r.worker.post(() -> { if (!r.closed) r.extra(row); });
    }
    private void extra(Events.Row row) {
        write(() -> {
            session.line(row.toString());
            String type = row.optString("type");
            if (state.continuousMotion && "motionStart".equals(type))
                state.coverage.start(row.optBoolean("gyro"), row.optBoolean("gravity"));
            if ("motion".equals(type)) {
                ++state.motionSamples;
                if (state.continuousMotion && row.has("x") && row.has("y") && row.has("z"))
                    state.coverage.sample(row.optString("sensor"), row.optLong("elapsedNs"));
            }
            if ("networkLocation".equals(row.optString("type")) && row.has("elapsedNs")
                    && !row.optBoolean("mock") && networkTimes.add(row.optLong("elapsedNs"))) ++state.networkFixes;
        });
    }

    // Follow Assist's lifetime, including an early reply, disconnect or failure.
    // Continuous recording keeps its own GPS listener between Assist searches.
    private volatile long burstUntil;
    private long burstId;
    static void beginBurst(int id, long until) {
        Recorder r = journal;
        if (r == null || r.state.stopping ||
                !(r.state.bursts || (r.state.motion && !r.state.continuousMotion))) return;
        r.burstUntil = until;
        r.worker.post(() -> r.write(() -> r.startBurst(Integer.toUnsignedLong(id), until)));
    }
    private void startBurst(long id, long until) throws IOException {
        burstId = id;
        if (state.bursts) {
            state.attempts++;
            state.sampling = true;
            session.line(totals("burstStart").v("id", id).toString());
        }
        long remaining = until - SystemClock.elapsedRealtime();
        if (burstUntil != until || state.stopping) return; // endBurst follows the final fix in the queue.
        if (remaining <= 0) { finishBurst(); return; }
        worker.postDelayed(expireBurst, remaining);
        if (state.bursts) {
            listen();
            notices.notify(NOTICE, notice());
        }
        if (state.motion && !state.continuousMotion && burstUntil == until && !state.stopping) {
            sensors = new SearchSensors(id, until, getSystemService(SensorManager.class), this::extra);
            sensors.listen(worker);
        }
    }
    static void assistFix(Location f) {
        Recorder r = journal;
        if (r == null || !r.state.bursts || r.state.stopping || r.burstUntil == 0) return;
        Events.Row row = Events.fix(f);
        r.worker.post(() -> r.write(() -> {
            r.session.line(row.v("id", r.burstId).toString());
            r.state.fixes++;
            r.state.fixAt = f.getElapsedRealtimeMillis();
        }));
    }
    static void endBurst() {
        Recorder r = journal;
        if (r == null || r.burstUntil == 0) return;
        r.burstUntil = 0;
        r.worker.post(() -> r.write(r::finishBurst));
    }
    private final Runnable expireBurst = () -> write(this::finishBurst);
    private void finishBurst() throws IOException {
        worker.removeCallbacks(expireBurst);
        if (!state.continuousMotion && sensors != null) { sensors.close(); sensors = null; }
        if (!state.sampling || closed) return;
        unlisten();
        state.sampling = false;
        session.line(totals("burstEnd").v("id", burstId).toString());
        notices.notify(NOTICE, notice());
    }
    static void assistStopped() {
        link(Events.at("assistStop"));
        Recorder r = journal;
        if (r != null && r.state.linkedTest)
            r.worker.post(() -> r.write(() -> r.night.stop("Assist stopped")));
        if (r != null && r.state.bursts && !r.state.stopping) {
            r.state.stopping = true;
            r.worker.post(r::finishRecording);
        }
    }
    static volatile String problem;
    private Live state;
    private HandlerThread thread;
    private Handler worker;
    private LocationManager gps;
    private NotificationManager notices;
    private Session session;
    private FixTrial trial;
    private Overnight night;
    private int generation;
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
        String content = raw + "  ·  " + state.fixes + " GPS fixes";
        if (state.bursts) content = (state.sampling ? "Recording GPS" : "Waiting for badge")
                + "  ·  " + state.attempts + " searches  ·  " + state.freshEpochs + " raw epochs";
        if (state.trial) content = (state.nextAt == 0 ? "Sampling" : "Resting")
                + "  ·  " + state.useful + " of " + state.attempts + " rated 100 m or better";
        if (state.monitor) content = motionNotice + "  ·  " + content;
        if (state.continuousMotion) content = state.coverage.status(now) + "  ·  " + content;
        if (state.night) content = state.nightStatus;
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.status)
                .setContentTitle(state.night ? "Rail Sidecar · Overnight battery test" : state.trial ? "Rail Sidecar GPS test" : state.bursts ? "Rail Sidecar · Requests only" : "Rail Sidecar is recording").setContentIntent(open)
                .setContentText(content)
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
                worker.post(this::finishRecording);
            } else if (FixTrial.REQUEST.equals(action) && state.trial && !state.stopping) {
                worker.post(() -> write(this::probe));
            } else if (MARK.equals(action) && !state.stopping) {
                Events.Row mark = Events.at("mark"); // button time, before any pending I/O
                worker.post(() -> write(() -> {
                    session.line(mark.v("number", ++state.marks).toString());
                    session.checkpoint();
                }));
            }
            return START_NOT_STICKY;
        }
        if (!isStart(action) || ((BURSTS.equals(action) || LINK_TEST.equals(action)) && (!Assist.running || Assist.pairing))
                || (NIGHT.equals(action) && Assist.running)) {
            stopSelf();
            return START_NOT_STICKY;
        }
        if (LINK_TEST.equals(action) && Assist.exchanging) {
            problem = "Wait for the badge reply, then start the test.";
            stopSelf();
            return START_NOT_STICKY;
        }
        problem = null;
        state = new Live(intent);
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
        if (!state.trial && !state.stopping) journal = this;
        return START_NOT_STICKY;
    }

    interface Operation { void run() throws IOException; }

    void write(Operation op) {
        if (closed) return;
        try { op.run(); }
        catch (IOException e) { close("Storage error. Check free space and export the saved portion."); }
        catch (SecurityException e) { close("Recording stopped. Check precise location permission."); }
        catch (RuntimeException e) { close(state.night ? "Battery test interrupted. Export the saved portion."
                : "Recording stopped. Check GPS and restart recording."); }
    }

    private void begin() throws IOException {
        state.enabled = gps.isProviderEnabled(LocationManager.GPS_PROVIDER);
        if (!state.enabled) {
            close("Switch on Location and try again.");
            return;
        }
        session = state.night ? new Session(getFilesDir(), state.wall, "-power")
                : new Session(getFilesDir(), state.wall, state.trial, state.bursts);
        state.file = session.file;
        Events.Row info = Events.start(gps).v("assist", Assist.running && !Assist.pairing)
                .v("linkSchema", 1).v("requestsOnly", state.bursts)
                .v(NETWORK, state.network).v(MOTION, state.motion).v(CONTINUOUS_MOTION, state.continuousMotion)
                .v(MONITOR, state.monitor || state.night).v(SHARE_ROLLING, state.rolling != null)
                .v("codeAudit", 1).v("transportAudit", 1).v("phaseAudit", 1);
        if (state.night) {
            night = new Overnight(this, state, worker, session);
            info.v("powerPlan", state.linkedTest ? PowerRun.LINK : PowerRun.PHONE)
                    .v("phaseMs", state.linkedTest ? 2400000 : PowerRun.HOUR);
        }
        if (state.trial) {
            trial = new FixTrial(this, state);
            info.v("windowMs", FixTrial.WINDOW_MS).v("spacingMs", FixTrial.SPACING_MS);
        }
        session.line(info.toString());
        if (!state.trial) {
            IntentFilter filter = new IntentFilter(Intent.ACTION_SCREEN_OFF);
            filter.addAction(Intent.ACTION_SCREEN_ON);
            filter.addAction(Intent.ACTION_POWER_CONNECTED);
            filter.addAction(Intent.ACTION_POWER_DISCONNECTED);
            if (state.night) {
                filter.addAction(Overnight.STEP);
                filter.addAction(Intent.ACTION_BATTERY_LOW);
                filter.addAction(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED);
            }
            registerReceiver(power, filter, null, worker, RECEIVER_NOT_EXPORTED);
            powerRegistered = true;
            session.line(totals("power").v("edge", "start").toString());
        }
        if (night != null) {
            state.starting = false;
            night.start();
            return;
        }
        if (state.monitor) {
            state.train = new TrainMotion(getSystemService(SensorManager.class), worker, this::rolling, state.rolling);
            Events.Row sensor = state.train.start();
            session.line(sensor.toString());
            if (!sensor.optBoolean("listening")) {
                motionNotice = "Accelerometer unavailable";
                notices.notify(NOTICE, notice());
            }
            checkpointAt = SystemClock.elapsedRealtime() + 60000;
        }
        if (state.continuousMotion) {
            sensors = new SearchSensors(JOURNEY, Long.MAX_VALUE, getSystemService(SensorManager.class), this::extra);
            boolean listening = sensors.listen(worker);
            if (closed) return;
            // Keep GPS and the journal running if a handset lacks motion sensors.
            // Non-wakeup sensors need this lease during the whole-ride experiment.
            if (listening) {
                motionLock = getSystemService(PowerManager.class).newWakeLock(
                        PowerManager.PARTIAL_WAKE_LOCK, "RailSidecar:Motion");
                motionLock.setReferenceCounted(false);
                motionLock.acquire(60000L);
            }
        }
        if (trial != null) probe();
        else if (state.bursts) {
            state.starting = false;
            session.checkpoint();
        } else {
            listen();
        }
        if (trial == null && (!state.bursts || state.continuousMotion)) worker.postDelayed(heartbeat, 10000);
    }

    // Use existing screen and power events for matching screen-off runs, including the control.
    private boolean powerRegistered;
    private final BroadcastReceiver power = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            write(() -> {
                if (Overnight.STEP.equals(intent.getAction())) { night.tick(); return; }
                session.line(totals("power").v("edge", intent.getAction()).toString());
                if (night != null) night.edge(intent.getAction());
            });
        }
    };

    private String motionNotice = "Train motion on";
    private long checkpointAt;
    private int lastDirection;
    void nightUpdate() {
        if (!notificationsOn()) { night.stop("Enable recording notifications"); return; }
        notices.notify(NOTICE, notice());
    }
    void rolling(Events.Row row) {
        write(() -> {
            session.line(row.toString());
            long now = SystemClock.elapsedRealtime();
            if (night != null && row.has("startNs")) night.block(row.optLong("startNs"));
            if ((state.bursts || state.night) && now >= checkpointAt) {
                session.checkpoint();
                checkpointAt = now + 60000;
            }
            if (state.night) return;
            int direction = row.optInt("direction");
            if (direction != 0 && direction != lastDirection && !state.stopping) {
                lastDirection = direction;
                long end = (row.optLong("startNs") + RollingDetector.STEP) / 1_000_000;
                long wall = System.currentTimeMillis() - (now - end);
                motionNotice = (direction > 0 ? "Rolling at " : "Quiet at ")
                        + android.text.format.DateFormat.getTimeFormat(this).format(new java.util.Date(wall));
                notices.notify(NOTICE, notice());
            }
        });
    }

    private boolean notificationsOn() {
        return notices.areNotificationsEnabled()
                && notices.getNotificationChannel(CHANNEL).getImportance() != NotificationManager.IMPORTANCE_NONE;
    }

    private void probe() throws IOException {
        if (trial == null || !trial.due()) return;
        if (!notificationsOn()) {
            close("Test stopped. Enable recording notifications.");
            return;
        }
        if (!gps.isProviderEnabled(LocationManager.GPS_PROVIDER)) {
            close("Test stopped. Switch on Location.");
            return;
        }
        trial.acquire();
        // Keep the cache separate. It may be from our own previous window.
        Location cached = gps.getLastKnownLocation(LocationManager.GPS_PROVIDER);
        if (cached != null) session.line(Events.fixMeta("lastKnown", cached).toString());
        session.line(trial.start().toString());
        worker.postDelayed(endProbe, FixTrial.WINDOW_MS);
        listen();
        notices.notify(NOTICE, notice());
    }

    private final Runnable endProbe = () -> write(() -> {
        unlisten();
        session.line(trial.finish().toString());
        session.checkpoint();
        if (state.attempts >= FixTrial.LIMIT) { close(null); return; }
        trial.rest();
        notices.notify(NOTICE, notice());
    });

    private void listen() throws IOException {
        int id = ++generation;
        Executor receiver = command -> worker.post(() -> {
            if (id == generation && !closed && !(state.monitor && state.stopping)) command.run();
        });
        if (!state.bursts) {
            LocationRequest.Builder request = new LocationRequest.Builder(1000)
                    .setQuality(LocationRequest.QUALITY_HIGH_ACCURACY).setMaxUpdateDelayMillis(0);
            if (trial != null) request.setDurationMillis(FixTrial.WINDOW_MS);
            gps.requestLocationUpdates(LocationManager.GPS_PROVIDER, request.build(), receiver, location);
        }
        boolean skyOk = false, navOk = false;
        try { skyOk = gps.registerGnssStatusCallback(receiver, sky); }
        catch (UnsupportedOperationException ignored) {}
        boolean full = false;
        state.registered = false;
        try {
            GnssMeasurementRequest raw = new GnssMeasurementRequest.Builder()
                    .setFullTracking(trial == null && !state.bursts).setIntervalMillis(1000).build();
            state.registered = gps.registerGnssMeasurementsCallback(raw, receiver, measurements);
            full = state.registered && trial == null && !state.bursts;
        } catch (UnsupportedOperationException | IllegalArgumentException ignored) {}
        if (!state.registered && trial == null && !state.bursts) {
            try { state.registered = gps.registerGnssMeasurementsCallback(receiver, measurements); }
            catch (UnsupportedOperationException ignored) {}
        }
        try { navOk = gps.registerGnssNavigationMessageCallback(receiver, nav); }
        catch (UnsupportedOperationException ignored) {}
        session.line(Events.at("listeners").v("raw", state.registered).v("fullRequested", full)
                .v("sky", skyOk).v("nav", navOk).toString());
        if (!state.bursts) session.checkpoint();
        state.starting = false;
    }

    private Events.Row totals(String type) {
        return Events.at(type).v("epochs", state.epochs).v("freshEpochs", state.freshEpochs)
                .v("fixes", state.fixes).v("marks", state.marks).v("motionSamples", state.motionSamples)
                .v("motionOverlapMs", state.continuousMotion ? state.coverage.millis() : null)
                .v("uptimeMs", SystemClock.uptimeMillis()).v("enabled", state.enabled)
                .v("assist", Assist.running && !Assist.pairing)
                .v("interactive", getSystemService(PowerManager.class).isInteractive())
                .v("charging", getSystemService(BatteryManager.class).isCharging())
                .v("chargeUah", getSystemService(BatteryManager.class)
                        .getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER));
    }

    private final Runnable heartbeat = new Runnable() {
        @Override public void run() {
            write(() -> {
                if (!notificationsOn()) {
                    close("Recording stopped. Enable recording notifications.");
                    return;
                }
                session.line(totals("beat").toString());
                session.checkpoint();
                if (motionLock != null) motionLock.acquire(60000L);
                if (beats++ % 3 == 0) notices.notify(NOTICE, notice());
                worker.postDelayed(this, 10000);
            });
        }
    };

    private final LocationListener location = new LocationListener() {
        @Override public void onLocationChanged(Location f) {
            write(() -> {
                if (trial != null && !trial.fresh(f)) {
                    session.line(Events.fixMeta("otherFix", f).toString());
                    return;
                }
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
        @Override public void onFirstFix(int ms) {
            write(() -> session.line(Events.at("firstFix").v("ttffMs", ms).toString()));
        }
        @Override public void onStarted() { write(() -> session.line(Events.at("engineOn").toString())); }
        @Override public void onStopped() { write(() -> session.line(Events.at("engineOff").toString())); }
    };
    private final GnssNavigationMessage.Callback nav = new GnssNavigationMessage.Callback() {
        @Override public void onGnssNavigationMessageReceived(GnssNavigationMessage m) {
            write(() -> session.line(Events.nav(m).toString()));
        }
    };

    private void unlisten() {
        ++generation;
        try { gps.unregisterGnssMeasurementsCallback(measurements); } catch (RuntimeException ignored) {}
        try { gps.unregisterGnssNavigationMessageCallback(nav); } catch (RuntimeException ignored) {}
        try { gps.unregisterGnssStatusCallback(sky); } catch (RuntimeException ignored) {}
        if (!state.bursts) try { gps.removeUpdates(location); } catch (RuntimeException ignored) {}
    }

    void finishRecording() {
        if (closed) return;
        if (state.train != null) state.train.finish(() -> close(null));
        else close(null);
    }

    private void close(String error) {
        if (closed) return;
        state.stopping = closed = true;
        if (journal == this) journal = null;
        if (night != null) night.shutdown();
        if (state.linkedTest) stopService(new Intent(this, Assist.class));
        worker.removeCallbacks(heartbeat);
        worker.removeCallbacks(endProbe);
        worker.removeCallbacks(expireBurst);
        if (powerRegistered) {
            try { unregisterReceiver(power); } catch (IllegalArgumentException ignored) {}
        }
        Events.Row rollingEnd = state.train == null ? null : state.train.close();
        Events.Row motionEnd = sensors == null ? null : sensors.stopMotion();
        sensors = null;
        if (motionLock != null && motionLock.isHeld()) motionLock.release();
        if (state.bursts && state.sampling) unlisten();
        // Publish the file before any binder call that waits for receiver shutdown.
        if (session != null) {
            try {
                if (error == null) {
                    if (rollingEnd != null) session.line(rollingEnd.toString());
                    if (motionEnd != null) session.line(motionEnd.toString());
                    Events.Row result = night == null ? null : night.result();
                    if (result != null) session.line(result.toString());
                    session.line(totals("stop").toString());
                    session.complete();
                    if (result != null) getSharedPreferences(Overnight.RESULTS, MODE_PRIVATE).edit()
                            .putString(session.file.getName().replace(".part", ""), result.optString("summary")).apply();
                } else session.abort();
            } catch (IOException e) {
                session.abort();
                error = "Storage error. Export the saved portion.";
            }
        }
        problem = error;
        state.finalized = true;
        if (!state.bursts && !state.night) unlisten();
        if (trial != null) trial.stop();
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
