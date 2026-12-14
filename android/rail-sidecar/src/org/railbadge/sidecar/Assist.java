// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.app.*;
import android.bluetooth.*;
import android.bluetooth.le.*;
import android.companion.CompanionDeviceManager;
import android.content.*;
import android.content.pm.ServiceInfo;
import android.location.*;
import android.os.*;
import android.provider.Settings;
import android.util.Base64;
import java.util.Collections;
import java.util.TimeZone;
import java.time.Instant;
import java.time.ZoneId;
import java.util.Locale;

/** One filtered scan per travel session. All GATT and location callbacks use the main looper. */
public final class Assist extends Service {
    static final String PAIR = "pair", START = "assist", STOP = "stop_assist", CHANNEL = "badge";
    static final int NOTICE = 27;
    static volatile boolean running, pairing;
    static volatile String status = "";
    private final Handler main = new Handler(Looper.getMainLooper());
    private BluetoothLeScanner scanner;
    private BluetoothDevice device;
    private BluetoothGatt link;
    private BluetoothGattCharacteristic data;
    private LocationManager gps;
    private LocationListener listener;
    private Location best;
    private AssistPacket.Budget budget;
    private int boot, reason, detail, bestRadius;
    private String deliveryStatus, orbitStatus;
    private boolean stale, cachedBest, replied;
    private long searchStart, searchEnd, firstFixNs;
    private PowerManager.WakeLock wake;
    private AssistPacket request;
    private byte[] second;
    private AssistSignals signals;
    private boolean signalWrite, ending, offered, collected, provisional;
    private int window;
    private boolean scanning, stopping, askedBond;
    private int association, replies, fixes, windows, cachedSent;
    private final java.util.HashSet<Long> cachedTimes = new java.util.HashSet<>();
    private boolean cacheWrite;
    private long connectedAt, listeningAt, gpsMs;
    private String address;
    private final Runnable timeout = () -> finish("Badge timed out");
    private final Runnable endGPS = () -> respond(best);
    private final Runnable probe = this::checkReception;

    static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("badge", MODE_PRIVATE);
    }
    static String saved(Context c) { return prefs(c).getString("address", null); }
    static void remove(Context c, int id) {
        if (id < 0) return;
        try { c.getSystemService(CompanionDeviceManager.class).disassociate(id); }
        catch (RuntimeException ignored) { /* Android can remove the association first. */ }
    }
    static void forget(Context c) {
        if (running) return;
        remove(c, prefs(c).getInt("association", -1));
        prefs(c).edit().remove("association").remove("address").apply();
        status = "Forget Rail S3 in Android Bluetooth settings too.";
    }

    private Notification notice() {
        int flags = PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT;
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class), flags);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, Assist.class).setAction(STOP), flags);
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.status)
                .setContentTitle(pairing ? "Pair Rail S3" : "Rail Sidecar · Assist")
                .setContentText(status).setContentIntent(open).setOngoing(true).setOnlyAlertOnce(true)
                .setVisibility(Notification.VISIBILITY_PRIVATE)
                .setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
                .addAction(new Notification.Action.Builder(null, "Stop", stop).build()).build();
    }
    private void update(String text) {
        status = text;
        if (!pairing) status += " · " + replies + " replies · " + fixes + " fixes"
                + (cachedSent == 0 ? "" : " · " + cachedSent + " historical") + " · " + windows
                + " GPS starts · " + ((gpsMs + 500) / 1000) + " s";
        if (!stopping) getSystemService(NotificationManager.class).notify(NOTICE, notice());
    }
    @Override public IBinder onBind(Intent intent) { return null; }
    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (intent == null || STOP.equals(intent.getAction())) {
            stop("Stopped");return START_NOT_STICKY;
        }
        if (running || stopping) return START_NOT_STICKY;
        pairing = PAIR.equals(intent.getAction());
        running = true;
        address = pairing ? intent.getStringExtra("address") : saved(this);
        association = pairing ? intent.getIntExtra("association", -1) : prefs(this).getInt("association", -1);
        try {
            NotificationManager nm = getSystemService(NotificationManager.class);
            nm.createNotificationChannel(new NotificationChannel(CHANNEL, "Badge", NotificationManager.IMPORTANCE_LOW));
            status = pairing ? "Connecting to badge…" : "Waiting for badge";
            startForeground(NOTICE, notice(), ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
                    | (pairing ? 0 : ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION));
            if (!nm.areNotificationsEnabled() || nm.getNotificationChannel(CHANNEL).getImportance() == NotificationManager.IMPORTANCE_NONE)
                throw new IllegalStateException();
            BluetoothAdapter adapter = getSystemService(BluetoothManager.class).getAdapter();
            if (adapter == null || !adapter.isEnabled() || !BluetoothAdapter.checkBluetoothAddress(address))
                throw new IllegalStateException();
            device = adapter.getRemoteLeDevice(address, BluetoothDevice.ADDRESS_TYPE_PUBLIC);
            if (!pairing && device.getBondState() != BluetoothDevice.BOND_BONDED) {
                stop("Bluetooth bond missing. Forget and pair again.");return START_NOT_STICKY;
            }
            scanner = adapter.getBluetoothLeScanner();
            gps = getSystemService(LocationManager.class);
            wake = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "RailSidecar:badge");
            wake.setReferenceCounted(false);
            if (pairing) connect();
            else {
                Recorder.link(Events.at("assistStart"));
                scan();
            }
        } catch (RuntimeException e) { stop("Check Bluetooth, Nearby devices and notifications."); }
        return START_NOT_STICKY;
    }

    private final ScanCallback scans = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult result) {
            if (scanning && address.equals(result.getDevice().getAddress())) connect();
        }
        @Override public void onScanFailed(int code) {
            if (scanning) stop("Bluetooth scan failed (" + code + "). Start Assist again.");
        }
    };
    private void scan() {
        if (stopping || scanning || link != null) return;
        try {
            ScanFilter filter = new ScanFilter.Builder().setDeviceAddress(address)
                    .setServiceUuid(new ParcelUuid(AssistPacket.SERVICE)).build();
            scanning = true;
            scanner.startScan(Collections.singletonList(filter),
                    new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_POWER).build(), scans);
        } catch (RuntimeException e) { stop("Switch on Bluetooth and start Assist again."); }
    }
    private void stopScan() {
        if (scanning) {
            scanning = false;
            try { scanner.stopScan(scans); } catch (RuntimeException ignored) {}
        }
    }
    private void connect() {
        stopScan();
        if (stopping || link != null) return;
        try {
            if (!pairing && device.getBondState() != BluetoothDevice.BOND_BONDED) {
                stop("Bluetooth bond missing. Forget and pair again.");return;
            }
            int limit = pairing ? 90_000 : 25_000;
            // The request specifies the GPS allowance after service discovery.
            // Release early on every reply, timeout and disconnect.
            wake.acquire(limit + 2000L);
            main.postDelayed(timeout, limit);
            link = device.connectGatt(this, false, callbacks, BluetoothDevice.TRANSPORT_LE,
                    BluetoothDevice.PHY_LE_1M_MASK, main);
            if (link == null) finish("Could not connect");
        } catch (RuntimeException e) { stop("Check Bluetooth access."); }
    }
    private final Runnable checkBond = new Runnable() {
        @Override public void run() {
            if (link == null || stopping) return;
            try {
                int bond = device.getBondState();
                if (bond == BluetoothDevice.BOND_BONDED) {
                    if (!link.discoverServices()) finish("Discovery failed");
                    return;
                }
                if (!pairing) { stop("Please pair the badge again.");return; }
                if (bond == BluetoothDevice.BOND_NONE && !askedBond && SystemClock.elapsedRealtime() - connectedAt >= 1800) {
                    askedBond = true;
                    if (!device.createBond()) { finish("Pairing failed");return; }
                }
                main.postDelayed(this, 350);
            } catch (RuntimeException e) { stop("Check Nearby devices access."); }
        }
    };
    private final BluetoothGattCallback callbacks = new BluetoothGattCallback() {
        @Override public void onConnectionStateChange(BluetoothGatt g, int result, int state) {
            if (link != g || stopping) return;
            if (result != BluetoothGatt.GATT_SUCCESS || state == BluetoothProfile.STATE_DISCONNECTED) {
                finish("Badge disconnected");return;
            }
            if (state == BluetoothProfile.STATE_CONNECTED) {
                connectedAt = SystemClock.elapsedRealtime();
                if (pairing) update("Compare the digits on both screens.");
                main.postDelayed(checkBond, 500);
            }
        }
        @Override public void onServicesDiscovered(BluetoothGatt g, int result) {
            if (link != g || stopping) return;
            try {
                BluetoothGattService service = g.getService(AssistPacket.SERVICE);
                data = service == null ? null : service.getCharacteristic(AssistPacket.DATA);
                if (result != BluetoothGatt.GATT_SUCCESS || data == null || !g.readCharacteristic(data))
                    finish("Could not read the badge");
            } catch (RuntimeException e) { stop("Check Bluetooth access."); }
        }
        @Override public void onCharacteristicRead(BluetoothGatt g, BluetoothGattCharacteristic c, byte[] bytes, int result) {
            if (link != g || c != data || stopping || request != null) return;
            request = AssistPacket.parse(bytes);
            if (result != BluetoothGatt.GATT_SUCCESS || request == null ||
                    pairing != (request.kind == AssistPacket.PAIR)) {
                finish("Check pairing on the badge");return;
            }
            if (!pairing) {
                searchStart = searchEnd = 0;
                cachedBest = replied = false;
                reason = detail = 0;
                orbitStatus = null;
                Recorder.link(event("assistRequest").v("manual", request.manual)
                        .v("windowMs", request.duration).v("targetM", request.target)
                        .v("extended", request.extended).v("rawLink", request.raw).v("orbits", request.orbits)
                        .v("seed", request.seed).v("history", request.history));
            }
            if (request.kind == AssistPacket.POSITION) locate();
            else respond(null);
        }
        @Override public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int result) {
            if (link != g || c != data || stopping) return;
            if (result != BluetoothGatt.GATT_SUCCESS) { finish("Badge rejected reply");return; }
            if (signalWrite) {
                if (cacheWrite) { ++cachedSent;cacheWrite = false; }
                signalWrite = false;pump();return;
            }
            if (second != null) {
                byte[] fix = second;second = null;write(fix);return;
            }
            if (pairing) {
                if (!prefs(Assist.this).edit().putString("address", address).putInt("association", association).commit()) {
                    stop("Could not save pairing");return;
                }
                stop("Paired · Clock sent");return;
            }
            replied = true;
            ++replies;
            if (best != null) ++fixes;
            String message = best == null ? deliveryStatus : "Sent · ±" + (int)Math.ceil(best.getAccuracy()) + " m";
            if (orbitStatus != null) {
                if (request.seed) message = orbitStatus;
                else if (request.manual) message += " · " + orbitStatus;
            }
            finish(message);
        }
    };

    private boolean book(long[] starts) {
        SharedPreferences.Editor e = prefs(this).edit().putInt("boot", boot);
        for (int i = 0; i < starts.length; ++i) e.putLong("gps" + i, starts[i]);
        return e.commit();
    }
    private int retryMinute(long waitMs) {
        // Round up so that a tap at the displayed minute can actually start GPS.
        long minute = (System.currentTimeMillis() + waitMs + 59999) / 60000;
        return Instant.ofEpochMilli(minute * 60000).atZone(ZoneId.systemDefault()).toLocalTime().toSecondOfDay() / 60;
    }
    private boolean reserveGPS() {
        SharedPreferences store = prefs(this);
        boot = Settings.Global.getInt(getContentResolver(), Settings.Global.BOOT_COUNT, -1);
        if (boot < 0) return false;
        boolean same = store.getInt("boot", -1) == boot;
        long[] starts = new long[6];
        for (int i = 0; i < starts.length; ++i) starts[i] = same ? store.getLong("gps" + i, -1) : -1;
        AssistPacket.Budget plan = new AssistPacket.Budget(request, SystemClock.elapsedRealtime(), starts);
        if (plan.retryMs > 0) {
            detail = retryMinute(plan.retryMs);
            reason = AssistPacket.BUDGET;
            return false;
        }
        if (plan.duration == 0 || !book(plan.book(plan.duration))) return false;
        budget = plan;
        return true;
    }
    private String missed() {
        switch (reason) {
            case AssistPacket.BUDGET: return String.format(Locale.ROOT, "GPS available at %02d:%02d", detail/60, detail%60);
            case AssistPacket.LOW_BATTERY: return "GPS paused below 15% battery";
            case AssistPacket.GPS_OFF: return "Turn on Location";
            case AssistPacket.STALE: return "Only old fixes received";
            case AssistPacket.WIDE: return "Best radius " + detail + " m · update badge firmware";
            case AssistPacket.NO_FIX: return "No GPS fix in " + detail + " s";
            default: return "Check GPS access and precise location";
        }
    }
    private boolean usable(Location fix, long now) {
        return fix != null && !fix.isMock() && fix.hasAccuracy()
                && request.supported(fix.getAccuracy(), now - fix.getElapsedRealtimeMillis())
                && fix.getTime() >= 1577836800000L && fix.getTime() < 2147483647000L;
    }
    private void checkReception() {
        if (listener == null || !offered || signals == null || stopping) return;
        collected = request.extend(signals.heard);
        if (collected) {
            Recorder.link(event("assistCollect").v("satellites", Integer.bitCount(signals.heard)));
            update("Collecting satellite orbits");
            signals.priority(request.collecting());
            return;
        }
        // Keep the original manual search if its budget exceeds the probe.
        window = request.seed ? AssistPacket.SLOT : budget.duration;
        main.removeCallbacks(endGPS);
        long left = window - (SystemClock.elapsedRealtime() - listeningAt);
        if (left <= 0 || provisional) respond(best);
        else main.postDelayed(endGPS, left);
    }
    private void early() {
        if (!offered || (window != AssistPacket.COLLECT && !collected)) { respond(best);return; }
        if (provisional || signals == null) return;
        long age = SystemClock.elapsedRealtime() - best.getElapsedRealtimeMillis();
        byte[] pos = request.location(best.getLatitude(), best.getLongitude(), best.getAccuracy(),
                best.hasSpeed() ? best.getSpeed() : Float.NaN, best.hasBearing() ? best.getBearing() : Float.NaN, age);
        if (pos == null) return;
        byte[] clock = request.clock(best.getTime()+age, TimeZone.getDefault().getID(), true);
        clock[0] = 0x27;pos[0] = 0x28;
        provisional = true;
        firstFixNs = best.getElapsedRealtimeNanos();
        Recorder.link(event("assistEarly").v("fixNs", best.getElapsedRealtimeNanos()).v("utcMs", best.getTime()+age));
        signals.priority(clock, pos);
    }
    private void historical(Location fix, long now) {
        if (!request.history || fix == null || fix.isMock() || !fix.hasAccuracy()
                || fix.getElapsedRealtimeMillis() > now || cachedTimes.contains(fix.getTime())) return;
        byte[][] pair = request.historical(fix.getTime(), fix.getLatitude(), fix.getLongitude(), fix.getAccuracy(),
                fix.hasSpeed() ? fix.getSpeed() : Float.NaN, fix.hasBearing() ? fix.getBearing() : Float.NaN);
        if (pair == null) return;
        cachedTimes.add(fix.getTime());
        Recorder.link(event("assistHistory").v("utcMs", fix.getTime()).v("fixNs", fix.getElapsedRealtimeNanos())
                .v("ageMs", now - fix.getElapsedRealtimeMillis()).v("position", Base64.encodeToString(pair[1], Base64.NO_WRAP)));
        signals.priorityAt(fix.getElapsedRealtimeMillis(), pair);
    }
    private void locate() {
        reason = AssistPacket.FAULT;
        detail = bestRadius = 0;
        stale = false;
        try {
            int charge = getSystemService(BatteryManager.class).getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
            int currentBoot = Settings.Global.getInt(getContentResolver(), Settings.Global.BOOT_COUNT, -1);
            SharedPreferences store = prefs(this);
            long reserved = currentBoot == store.getInt("orbitBoot", -1) ? store.getLong("orbitUntil", 0) : 0;
            long checkedAt = SystemClock.elapsedRealtime();
            int pause = AssistPacket.orbitPause(charge, currentBoot, checkedAt, reserved);
            boolean candidate = request.orbits && pause == 0;
            // Constructing the write queue leaves all GNSS listeners off.
            // A cache hit can still reach the badge during a budget pause.
            if (request.raw) signals = new AssistSignals(gps, request, this::pump);
            Location cached = gps.getLastKnownLocation(LocationManager.GPS_PROVIDER);
            long now = SystemClock.elapsedRealtime();
            boolean fresh = usable(cached, now) && now - cached.getElapsedRealtimeMillis() <= 5000;
            boolean immediate = fresh && !candidate && !request.seed && cached.getAccuracy() <= request.target;
            if (!immediate) {
                historical(cached, now);
                if (link == null) return;
            }
            if (request.orbits && pause != 0) {
                long wait = Math.max(0, reserved - checkedAt);
                int minute = pause == AssistPacket.BUDGET ? retryMinute(wait) : 0;
                orbitStatus = pause == AssistPacket.BUDGET ?
                        String.format(Locale.ROOT, "Orbits available at %02d:%02d", minute/60, minute%60) :
                        pause == AssistPacket.LOW_BATTERY ? "Orbits need 20% battery" : "Orbit budget unavailable";
                Recorder.link(event("assistOrbitPause").v("reason", pause).v("retryMs", wait));
                // A position search still has its own, independent allowance.
                if (request.seed) { reason = pause;detail = minute;respond(null);return; }
            }
            if (fresh) {
                best = cached;cachedBest = true;
                if (immediate) { respond(best);return; }
            }
            if (charge < 15) { reason = AssistPacket.LOW_BATTERY;respond(best);return; }
            if (!gps.isProviderEnabled(LocationManager.GPS_PROVIDER)) { reason = AssistPacket.GPS_OFF;respond(best);return; }
            if (request.seed) boot = currentBoot;
            else if (!reserveGPS()) { respond(best);return; }
            // Reserve before opening GNSS. A crash consumes the full allowance.
            offered = candidate && store.edit().putInt("orbitBoot", boot)
                    .putLong("orbitUntil", SystemClock.elapsedRealtime()+AssistPacket.COLLECT+3600000L).commit();
            if (request.seed && !offered) { respond(null);return; }
            window = offered ? AssistPacket.COLLECT : budget.duration;
            main.removeCallbacks(timeout);
            main.postDelayed(timeout, window + 7000L);
            wake.acquire(window + 9000L);
            listener = new LocationListener() {
                @Override public void onLocationChanged(Location fix) {
                    if (listener != this || link == null || stopping) return;
                    Recorder.assistFix(fix);
                    long tick = SystemClock.elapsedRealtime();
                    if (fix.getElapsedRealtimeMillis() < listeningAt) {
                        historical(fix, tick);
                        if (link == null) return;
                    }
                    if (tick - listeningAt >= window) { respond(best);return; }
                    if (!usable(fix, tick) || fix.getElapsedRealtimeMillis() < listeningAt - 5000) {
                        long age = tick - fix.getElapsedRealtimeMillis();
                        if (age > 5000) stale = true;
                        else if (age >= 0 && !fix.isMock() && fix.hasAccuracy() && !request.extended) {
                            int radius = Math.min(65535, (int)Math.ceil(fix.getAccuracy()));
                            if (bestRadius == 0 || radius < bestRadius) bestRadius = radius;
                        }
                        return;
                    }
                    // Keep the best fix after a provisional delivery. An earlier
                    // fix remains available if no further observations arrive.
                    if (!usable(best, tick) || fix.getAccuracy() <= best.getAccuracy()
                            || (provisional && best.getElapsedRealtimeNanos() == firstFixNs)) {
                        best = fix;cachedBest = false;
                    }
                    if (best.getAccuracy() <= request.target || !request.extended) early();
                }
            };
            searchStart = SystemClock.elapsedRealtimeNanos();
            listeningAt = searchStart / 1000000;
            if (request.raw) {
                try { link.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH); } catch (RuntimeException ignored) {}
                signals.start(getMainExecutor());
            }
            gps.requestLocationUpdates(LocationManager.GPS_PROVIDER, new LocationRequest.Builder(1000)
                    .setQuality(LocationRequest.QUALITY_HIGH_ACCURACY).setDurationMillis(window).build(),
                    getMainExecutor(), listener);
            Recorder.beginBurst(request.id, listeningAt + window);
            ++windows;
            reason = AssistPacket.NO_FIX;
            detail = request.seed ? AssistPacket.SLOT / 1000 : budget.duration / 1000;
            update(request.seed ? "Checking satellite reception" : "Looking for a fix · up to " + detail + " s");
            main.postDelayed(endGPS, window);
            if (offered) {
                main.postDelayed(probe, AssistPacket.SLOT);
                if (best != null && best.getAccuracy() <= request.target) early();
            }
        } catch (RuntimeException e) { reason = AssistPacket.FAULT;respond(best); }
    }
    private void releaseGPS() {
        main.removeCallbacks(endGPS);main.removeCallbacks(probe);
        if (signals != null) signals.close();
        if (listener != null) {
            try { gps.removeUpdates(listener); } catch (RuntimeException ignored) {}
            listener = null;
            searchEnd = SystemClock.elapsedRealtimeNanos();
            Recorder.endBurst();
            long used = searchEnd / 1000000 - listeningAt;
            gpsMs += used;
            if (offered && !collected && budget != null && used <= budget.duration + 1000L)
                prefs(this).edit().remove("orbitUntil").apply();
            if (reason == AssistPacket.NO_FIX) detail = (int)((used+500)/1000);
            // Keep the original reservation on a crash, error or incomplete write.
            if (budget != null && used <= budget.duration - AssistPacket.SLOT && reason != AssistPacket.FAULT)
                book(budget.book(used));
        }
        budget = null;
    }
    private Events.Row event(String type) {
        return Events.at(type).v("id", Integer.toUnsignedLong(request.id)).v("kind", request.kind);
    }
    private void respond(Location fix) {
        if (ending || link == null) return;
        releaseGPS();
        best = fix;
        ending = true;
        pump();
    }
    private void pump() {
        if (signalWrite || link == null || stopping) return;
        byte[] p = signals == null ? null : signals.take();
        if (p != null) {
            signalWrite = true;cacheWrite = p[0] == AssistPacket.HISTORY_POSITION;
            write(p);return;
        }
        // Sample the clock after the last raw write has completed.
        if (ending) sendReply(best);
    }
    private void sendReply(Location fix) {
        long now = SystemClock.elapsedRealtime();
        best = request.kind == AssistPacket.POSITION && usable(fix, now) ? fix : null;
        long utc = System.currentTimeMillis();
        if (best != null) {
            long age = now - best.getElapsedRealtimeMillis();
            second = request.location(best.getLatitude(), best.getLongitude(), best.getAccuracy(),
                    best.hasSpeed() ? best.getSpeed() : Float.NaN, best.hasBearing() ? best.getBearing() : Float.NaN, age);
            if (second != null) utc = best.getTime() + age;
            else best = null;
        }
        String zone = TimeZone.getDefault().getID();
        byte[] clock;
        if (request.kind == AssistPacket.POSITION && second == null) {
            if (reason == AssistPacket.NO_FIX) {
                if (bestRadius > 0) { reason = AssistPacket.WIDE;detail = bestRadius; }
                else if (stale || fix != null) reason = AssistPacket.STALE;
            }
            deliveryStatus = missed();
            clock = request.miss(utc, zone, reason, detail);
        } else {
            deliveryStatus = "Clock sent";
            clock = request.clock(utc, zone, second != null);
        }
        if (!pairing) {
            Events.Row sent = event("assistReply").v("utcMs", utc)
                    .v("clock", Base64.encodeToString(clock, Base64.NO_WRAP))
                    .v("reason", best == null ? reason : 0).v("detail", best == null ? detail : 0);
            if (searchStart != 0) sent.v("startNs", searchStart).v("endNs", searchEnd);
            if (best != null) sent.v("fixNs", best.getElapsedRealtimeNanos()).v("cached", cachedBest)
                    .v("accuracyM", best.getAccuracy()).v("position", Base64.encodeToString(second, Base64.NO_WRAP));
            if (signals != null) sent.v("writes", signals.writes).v("skipped", signals.skipped)
                    .v("navSV", Integer.bitCount(signals.heard)).v("collected", collected);
            Recorder.link(sent);
        }
        write(clock);
    }
    private void write(byte[] packet) {
        try {
            if (device.getBondState() != BluetoothDevice.BOND_BONDED ||
                    link.writeCharacteristic(data, packet, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT)
                            != BluetoothStatusCodes.SUCCESS) finish("Send failed");
        } catch (RuntimeException e) { stop("Check Bluetooth access."); }
    }
    private void release() {
        main.removeCallbacks(timeout);main.removeCallbacks(checkBond);
        releaseGPS();stopScan();
        if (!pairing && request != null)
            Recorder.link(event("assistEnd").v("ack", replied));
        signals = null;
        ending = signalWrite = cacheWrite = offered = collected = provisional = false;
        cachedTimes.clear();
        BluetoothGatt old = link;link = null;request = null;best = null;second = null;data = null;
        if (old != null) {
            try { old.disconnect(); } catch (RuntimeException ignored) {}
            try { old.close(); } catch (RuntimeException ignored) {}
        }
        if (wake != null && wake.isHeld()) wake.release();
    }
    private void finish(String reason) {
        if (stopping) return;
        if (pairing) { stop(reason);return; }
        release();update(reason);
        main.postDelayed(this::scan, 2500);
    }
    private void stop(String reason) {
        if (stopping) return;
        stopping = true;release();update(reason);stopSelf();
    }
    @Override public void onDestroy() {
        stopping = true;main.removeCallbacksAndMessages(null);release();
        if (pairing && !prefs(this).contains("address")) remove(this, association);
        boolean wasPairing = pairing;
        running = pairing = false;
        if (!wasPairing) Recorder.assistStopped();
        stopForeground(STOP_FOREGROUND_REMOVE);
        super.onDestroy();
    }
}
