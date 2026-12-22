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
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Collections;
import java.util.TimeZone;
import java.time.Instant;
import java.time.ZoneId;
import java.util.Locale;

/** One filtered scan per travel session. All GATT and location callbacks use the main looper. */
public final class Assist extends Service {
    static final String PAIR = "pair", START = "assist", STOP = "stop_assist", CHANNEL = "badge";
    static final int NOTICE = 27;
    static final String SHARE_NETWORK = "shareNetwork";
    static volatile boolean running, pairing;
    static boolean exchanging; // Main looper. Finish an existing GPS request before starting a test.
    static volatile String status = "";
    private final Handler main = new Handler(Looper.getMainLooper());
    private BluetoothLeScanner scanner;
    private BluetoothDevice device;
    private BluetoothGatt link;
    private BluetoothGattCharacteristic data;
    private LocationManager gps;
    private LocationListener listener;
    private AssistPacket.FixWindow<Location> positions;
    private AssistPacket.Budget budget;
    private int boot, reason, detail, bestRadius;
    private String deliveryStatus;
    private boolean stale, acquired, replied;
    private long searchStart, searchEnd;
    private PowerManager.WakeLock wake;
    private AssistPacket request;
    private byte[] firstRead;
    private byte[] second;
    private AssistSignals signals;
    private Recorder.Live monitor;
    private RollingOutbox.Transfer rolling;
    private int blocksSent;
    private final SignalOutbox.Pending pending = new SignalOutbox.Pending();
    private boolean signalWrite, ending, waitingMtu;
    private OrbitForecast.Transfer forecast;
    private int mtu = 23;
    private int window;
    private boolean extendedSearch;
    private boolean scanning, stopping, askedBond;
    private int association, replies, fixes, windows, cachedSent, networkSent;
    private boolean shareNetwork, networkWrite;
    private SearchSensors networkLookup;
    private long lastNetwork = -1;
    private boolean cacheWrite;
    private long connectedAt, listeningAt, gpsMs;
    // Elapsed clock only. The badge request ID arrives after encryption.
    private long scanNs, callbackNs, connectNs, servicesNs, readNs;
    private int gattResult;
    private String address;
    private boolean timedOut;
    private final Runnable timeout = () -> { timedOut = true;finish("Badge timed out"); };
    private final Runnable endGPS = this::deadline;
    private void deadline() {
        long now = SystemClock.elapsedRealtime();
        if (listener == null) return;
        long remaining = listeningAt + window - now;
        if (remaining > 0 && (extendedSearch || (request.adaptive && window > AssistPacket.SLOT
                && signals.progress.extend(now)))) {
            extendedSearch = true;
            main.postDelayed(endGPS, remaining);
            return;
        }
        respond();
    }
    private final Runnable mtuTimeout = this::beginReply;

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
        OrbitJob.disable(c);
        prefs(c).edit().remove("association").remove("address").remove(SHARE_NETWORK).apply();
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
                + (cachedSent == 0 ? "" : " · " + cachedSent + " historical")
                + (networkSent == 0 ? "" : " · " + networkSent + " network")
                + (blocksSent == 0 ? "" : " · " + blocksSent + " motion blocks") + " · " + windows
                + " GPS starts · " + ((gpsMs + 500) / 1000) + " s";
        if (!stopping) getSystemService(NotificationManager.class).notify(NOTICE, notice());
    }
    @Override public IBinder onBind(Intent intent) { return null; }
    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (intent == null || STOP.equals(intent.getAction())) {
            stop("Stopped");return START_NOT_STICKY;
        }
        if (running || stopping) return START_NOT_STICKY;
        Recorder.Live log = Recorder.live;
        if (log != null && log.night) { stopSelf(); return START_NOT_STICKY; }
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
                OrbitJob.enable(this);
                Recorder.link(Events.at("assistStart"));
                scan();
            }
        } catch (RuntimeException e) { stop("Check Bluetooth, Nearby devices and notifications."); }
        return START_NOT_STICKY;
    }

    private final ScanCallback scans = new ScanCallback() {
        @Override public void onScanResult(int type, ScanResult result) {
            if (!scanning || !address.equals(result.getDevice().getAddress())) return;
            callbackNs = SystemClock.elapsedRealtimeNanos();
            PowerManager power = getSystemService(PowerManager.class);
            Recorder.link(Events.at("assistSeen").v("scanNs", scanNs).v("seenNs", result.getTimestampNanos())
                    .v("callbackNs", callbackNs).v("rssi", result.getRssi()).v("interactive", power.isInteractive())
                    .v("idle", power.isDeviceIdleMode()));
            connect();
        }
        @Override public void onScanFailed(int code) {
            if (!scanning) return;
            Recorder.link(Events.at("assistScanFailed").v("scanNs", scanNs).v("code", code));
            stop("Bluetooth scan failed (" + code + "). Start Assist again.");
        }
    };
    private void scan() {
        if (stopping || scanning || link != null) return;
        try {
            ScanFilter filter = new ScanFilter.Builder().setDeviceAddress(address)
                    .setServiceUuid(new ParcelUuid(AssistPacket.SERVICE)).build();
            scanning = true;
            scanNs = SystemClock.elapsedRealtimeNanos();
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
            exchanging = true;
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
                gattResult = result;
                finish("Badge disconnected");return;
            }
            if (state == BluetoothProfile.STATE_CONNECTED) {
                connectNs = SystemClock.elapsedRealtimeNanos();
                connectedAt = SystemClock.elapsedRealtime();
                if (pairing) update("Compare the digits on both screens.");
                main.postDelayed(checkBond, 500);
            }
        }
        @Override public void onServicesDiscovered(BluetoothGatt g, int result) {
            if (link != g || stopping) return;
            try {
                gattResult = result;
                BluetoothGattService service = g.getService(AssistPacket.SERVICE);
                data = service == null ? null : service.getCharacteristic(AssistPacket.DATA);
                if (result == BluetoothGatt.GATT_SUCCESS && data != null)
                    servicesNs = SystemClock.elapsedRealtimeNanos();
                if (result != BluetoothGatt.GATT_SUCCESS || data == null || !g.readCharacteristic(data))
                    finish("Could not read the badge");
            } catch (RuntimeException e) { stop("Check Bluetooth access."); }
        }
        @Override public void onCharacteristicRead(BluetoothGatt g, BluetoothGattCharacteristic c, byte[] bytes, int result) {
            if (link != g || c != data || stopping || request != null) return;
            gattResult = result;
            AssistPacket parsed = result != BluetoothGatt.GATT_SUCCESS ? null : firstRead == null
                    ? AssistPacket.parse(bytes) : AssistPacket.negotiated(firstRead, bytes);
            Recorder.Live current = Recorder.live;
            boolean night = current != null && current.linkedTest;
            if (firstRead == null && parsed != null && !pairing
                    && (parsed.kind == AssistPacket.POSITION || parsed.check ||
                    (night && parsed.kind == AssistPacket.SYNC && parsed.night == null && !parsed.rollingOnly))) {
                firstRead = bytes.clone();
                try {
                    if (g.readCharacteristic(c)) return;
                } catch (RuntimeException ignored) { /* Use the original request. */ }
                firstRead = null;
            }
            if (parsed == null || pairing != (parsed.kind == AssistPacket.PAIR)) {
                finish("Check pairing on the badge");return;
            }
            request = parsed;
            positions = request.new FixWindow<>();
            if (!pairing) {
                readNs = SystemClock.elapsedRealtimeNanos();
                searchStart = searchEnd = 0;
                acquired = replied = false;
                reason = detail = 0;
                monitor = current;
                if (night && (monitor.stopping || !(request.rollingOnly ||
                        (request.night != null && request.night.run == monitor.nightId) ||
                        (request.canStartNight && monitor.nightId < 0)))) {
                    if (monitor.nightId < 0 && request.kind == AssistPacket.SYNC && !request.check)
                        monitor.nightStatus = "Check badge charge and firmware, then retry Sync clock";
                    finish("Use Sync clock on a charged, unplugged badge with overnight testing"); return;
                }
                if (!night && request.night != null) { finish("Battery test ended"); return; }
                if (!night && request.forecast) forecast = OrbitJob.transfer(request.id);
                if (request.rolling && monitor != null && !monitor.stopping && monitor.rolling != null
                        && getSystemService(BatteryManager.class).getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY) >= 15)
                    rolling = monitor.rolling.snapshot();
                Recorder.link(event("assistRequest").v("manual", request.manual)
                        .v("windowMs", request.duration).v("targetM", request.target).v("check", request.check)
                        .v("boundary", request.night == null ? null : request.night.index)
                        .v("extended", request.extended).v("rawLink", request.raw).v("history", request.history)
                        .v("motionQuality", request.motion).v("rolling", request.rolling).v("rollingOnly", request.rollingOnly)
                        .v("forecast", request.forecast).v("records", forecast == null ? 0 : forecast.count));
            }
            if (forecast != null) {
                try {
                    g.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH);
                    if (g.requestMtu(247)) {
                        waitingMtu = true;
                        main.postDelayed(mtuTimeout, 1000);
                        return;
                    }
                } catch (RuntimeException ignored) { /* Default ATT framing. */ }
            }
            beginReply();
        }
        @Override public void onMtuChanged(BluetoothGatt g, int size, int result) {
            if (link != g || !waitingMtu || stopping) return;
            if (result == BluetoothGatt.GATT_SUCCESS && size >= 23) mtu = size;
            beginReply();
        }
        @Override public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int result) {
            if (link != g || c != data || stopping) return;
            if (result != BluetoothGatt.GATT_SUCCESS) { gattResult = result;finish("Badge rejected reply");return; }
            if (rolling != null && rolling.count != 0) {
                blocksSent += rolling.count;
                Recorder.link(event("assistRollingAck").v("endMs", rolling.end).v("blocks", rolling.count));
                rolling.ack();pump();return;
            }
            if (signalWrite) {
                if (cacheWrite) {
                    boolean burst = signals.outbox.burstFix();
                    if (burst) ++fixes;else ++cachedSent;
                    Recorder.link(event("assistHistoryAck").v("utcMs", signals.outbox.fixUtc()).v("burst", burst));
                    cacheWrite = false;
                }
                SignalOutbox.Codes codes = signals == null ? null : signals.outbox.ack();
                if (codes != null && Recorder.live != null)
                    Recorder.link(event("assistCodesAck").v("source", codes.source)
                            .v("utcMs", codes.utc).v("sv", codes.sv).v("retry", codes.retry));
                if (networkWrite) { ++networkSent;networkWrite = false; }
                signalWrite = false;pump();return;
            }
            if (second != null) {
                byte[] fix = second;second = null;write(fix);return;
            }
            if (pairing) {
                if (!prefs(Assist.this).edit().putString("address", address).putInt("association", association).commit()) {
                    stop("Could not save pairing");return;
                }
                OrbitJob.enable(Assist.this);
                stop("Paired · Clock sent");return;
            }
            replied = true;
            ++replies;
            if (positions.last != null) ++fixes;
            String message = positions.last == null ? deliveryStatus : "Sent · ±" + (int)Math.ceil(positions.last.getAccuracy()) + " m";
            if (forecast != null) message += " · " + forecast.count + " orbits";
            finish(message);
        }
    };

    private void beginReply() {
        main.removeCallbacks(mtuTimeout);
        waitingMtu = false;
        if (link == null || request == null || stopping) return;
        if (monitor != null && monitor.linkedTest && !request.rollingOnly) {
            deliveryStatus = "Battery test";
            write(request.nightReply(System.currentTimeMillis(), TimeZone.getDefault().getID()));
            return;
        }
        if (request.rollingOnly) { respond(); return; }
        if (request.check) { checkLocations(); return; }
        if (request.kind == AssistPacket.POSITION) { locate(); if (!ending && listener != null) pump(); }
        else respond();
    }
    private boolean book(long[] starts) {
        SharedPreferences.Editor e = prefs(this).edit().putInt("boot", boot);
        e.putInt("chargesMs", starts.length);
        for (int i = 0; i < starts.length; ++i) e.putLong("charge" + i, starts[i]);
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
        int count = same ? store.getInt("chargesMs", -1) : 0;
        if (count > AssistPacket.Budget.MAX_ENTRIES) return false;
        long[] starts = new long[count < 0 ? 6 : count];
        for (int i = 0; i < starts.length; ++i)
            starts[i] = store.getLong((count < 0 ? "gps" : "charge") + i, -1);
        if (count < 0) starts = AssistPacket.Budget.upgrade(starts);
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
    private boolean valid(Location fix, long now) {
        return fix != null && !fix.isMock() && fix.hasAccuracy() && fix.getAccuracy() > 0
                && Float.isFinite(fix.getAccuracy()) && fix.getElapsedRealtimeMillis() <= now
                && Math.abs(fix.getLatitude()) <= 90 && Math.abs(fix.getLongitude()) <= 180
                && fix.getTime() >= 1577836800000L && fix.getTime() < 2147483647000L;
    }
    private boolean usable(Location fix, long now) {
        return valid(fix, now) && request.supported(fix.getAccuracy(), now - fix.getElapsedRealtimeMillis());
    }
    private byte[] withMotion(byte[] header, Location fix) {
        return request.withMotion(header,
                fix.hasSpeed() && fix.hasSpeedAccuracy() ? fix.getSpeedAccuracyMetersPerSecond() : Float.NaN,
                fix.hasBearing() && fix.hasBearingAccuracy() ? fix.getBearingAccuracyDegrees() : Float.NaN);
    }
    private byte[][] asHistory(Location fix) {
        byte[][] pair = request.historical(fix.getTime(), fix.getLatitude(), fix.getLongitude(), fix.getAccuracy(),
                fix.hasSpeed() ? fix.getSpeed() : Float.NaN, fix.hasBearing() ? fix.getBearing() : Float.NaN);
        if (pair != null) pair[0] = withMotion(pair[0], fix);
        return pair;
    }
    private void offer(Location fix, long now, boolean eligible, boolean cached) {
        if (!valid(fix, now)) return;
        boolean previousCached = positions.cached;
        Location dated = positions.offer(fix, fix.getTime(), fix.getElapsedRealtimeNanos(),
                fix.getAccuracy(), eligible, cached);
        if (positions.last == fix) pending.forgetFix(fix.getElapsedRealtimeMillis());
        if (dated != null) queueDated(dated, now, dated == fix ? !cached : !previousCached);
    }
    private void queueDated(Location fix, long now, boolean burst) {
        byte[][] pair = asHistory(fix);
        if (pair == null) return;
        Recorder.link(event("assistHistory").v("utcMs", fix.getTime()).v("fixNs", fix.getElapsedRealtimeNanos())
                .v("burst", burst).v("ageMs", now - fix.getElapsedRealtimeMillis())
                .v("header", Base64.encodeToString(pair[0], Base64.NO_WRAP))
                .v("position", Base64.encodeToString(pair[1], Base64.NO_WRAP)));
        signals.outbox.priorityAt(fix.getElapsedRealtimeMillis(), pair, burst);
    }
    private void networkPosition(Location f, boolean cached) {
        if (!shareNetwork || ending || stopping || link == null || signals == null || f.isMock()
                || !f.hasAccuracy() || !LocationManager.NETWORK_PROVIDER.equals(f.getProvider())) return;
        long at = f.getElapsedRealtimeMillis(), now = SystemClock.elapsedRealtime();
        if (at == lastNetwork || at > now) return;
        byte[][] pair = request.network(f.getTime(), at, cached, f.getLatitude(), f.getLongitude(), f.getAccuracy());
        if (pair == null) return;
        lastNetwork = at;
        signals.outbox.priorityAt(at, pair);
        Recorder.link(event("assistNetwork").v("utcMs", f.getTime()).v("sampleMs", at)
                .v("ageMs", now-at).v("cached", cached).v("accuracyM", f.getAccuracy()));
        pump();
    }
    // Separate from locate(): a check has no GPS reservation, GPS listener,
    // motion burst, forecast download or extension. All fixes are dated.
    private final Runnable finishCheck = () -> {
        if (request != null && request.check) respond();
    };
    private void checkLocations() {
        signals = new AssistSignals(gps, request, this::pump, pending);
        shareNetwork = prefs(this).getBoolean(SHARE_NETWORK, false);
        try {
            Location f = gps.getLastKnownLocation(LocationManager.GPS_PROVIDER);
            offer(f, SystemClock.elapsedRealtime(), false, true);
            pump();
        } catch (RuntimeException ignored) { /* Network and clock still work. */ }
        if (link == null) return;
        if (shareNetwork) {
            long id = Integer.toUnsignedLong(request.id);
            Recorder.networkReport(SearchSensors.cache(id, gps, f -> networkPosition(f, true)));
            if (link == null) return;
            int charge = getSystemService(BatteryManager.class).getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
            if (charge >= 15) {
                // The provider can answer synchronously. Finish on the next
                // loop turn, after the location callback has queued its pair.
                long until = SystemClock.elapsedRealtime() + 3000;
                main.postDelayed(finishCheck, 3000);
                networkLookup = new SearchSensors(id, until, null, row -> {
                    Recorder.networkReport(row);
                    main.post(finishCheck);
                });
                networkLookup.request(gps, main, f -> networkPosition(f, false));
                return;
            }
        }
        respond();
    }
    private void locate() {
        reason = AssistPacket.FAULT;
        detail = bestRadius = 0;
        stale = false;
        try {
            int charge = getSystemService(BatteryManager.class).getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
            // Constructing the write queue leaves all GNSS listeners off.
            // A cache hit can still reach the badge during a budget pause.
            if (request.raw) signals = new AssistSignals(gps, request, this::pump, pending);
            shareNetwork = request.network && prefs(this).getBoolean(SHARE_NETWORK, false);
            if (shareNetwork || Recorder.wantsNetwork()) {
                Recorder.networkReport(SearchSensors.cache(Integer.toUnsignedLong(request.id), gps,
                        f -> networkPosition(f, true)));
                if (link == null) return;
            }
            Location cached = gps.getLastKnownLocation(LocationManager.GPS_PROVIDER);
            long now = SystemClock.elapsedRealtime();
            boolean fresh = usable(cached, now) && now - cached.getElapsedRealtimeMillis() <= 5000;
            offer(cached, now, fresh, true);
            if (fresh && cached.getAccuracy() <= request.target) {
                reason = AssistPacket.CACHED;
                respond();return;
            }
            if (charge < 15) { reason = AssistPacket.LOW_BATTERY;respond();return; }
            if (!gps.isProviderEnabled(LocationManager.GPS_PROVIDER)) { reason = AssistPacket.GPS_OFF;respond();return; }
            if (!reserveGPS()) { respond();return; }
            window = budget.duration;extendedSearch = false;
            main.removeCallbacks(timeout);
            main.postDelayed(timeout, window + 7000L);
            wake.acquire(window + 9000L);
            listener = new LocationListener() {
                @Override public void onLocationChanged(Location fix) {
                    onLocationChanged(Collections.singletonList(fix));
                }
                @Override public void onLocationChanged(java.util.List<Location> batch) {
                    if (listener != this || link == null || stopping) return;
                    // Finish the delivered batch before an early stop. Only
                    // callbacks to this Assist listener enter the outbox.
                    long tick = SystemClock.elapsedRealtime();
                    boolean done = tick - listeningAt >= window;
                    for (Location fix : batch) {
                        Recorder.assistFix(fix);
                        long at = fix.getElapsedRealtimeMillis();
                        boolean eligible = usable(fix, tick) && at >= listeningAt - 5000;
                        offer(fix, tick, eligible, at < listeningAt);
                        if (eligible) {
                            acquired |= at >= listeningAt;
                            done |= fix.getAccuracy() <= request.target || !request.extended;
                        } else if (tick - at > 5000) stale = true;
                        else if (at <= tick && !fix.isMock() && fix.hasAccuracy() && !request.extended) {
                            int radius = Math.min(65535, (int)Math.ceil(fix.getAccuracy()));
                            if (bestRadius == 0 || radius < bestRadius) bestRadius = radius;
                        }
                    }
                    if (done) respond();else pump();
                }
            };
            searchStart = SystemClock.elapsedRealtimeNanos();
            listeningAt = searchStart / 1000000;
            if (request.raw) {
                if (forecast == null) try { link.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH); } catch (RuntimeException ignored) {}
                signals.start(getMainExecutor());
            }
            gps.requestLocationUpdates(LocationManager.GPS_PROVIDER, new LocationRequest.Builder(1000)
                    .setQuality(LocationRequest.QUALITY_HIGH_ACCURACY).setDurationMillis(window).build(),
                    getMainExecutor(), listener);
            Recorder.beginBurst(request.id, listeningAt + window);
            if (shareNetwork || Recorder.wantsNetwork()) {
                networkLookup = new SearchSensors(Integer.toUnsignedLong(request.id), listeningAt + window,
                        null, Recorder::networkReport);
                networkLookup.request(gps, main, f -> networkPosition(f, false));
            }
            ++windows;
            reason = AssistPacket.NO_FIX;
            detail = (budget.duration + 999) / 1000;
            update("Looking for a fix · up to " + detail + " s");
            main.postDelayed(endGPS, request.adaptive ? Math.min(window, AssistPacket.SLOT) : window);
        } catch (RuntimeException e) { reason = AssistPacket.FAULT;respond(); }
    }
    private void releaseGPS() {
        main.removeCallbacks(endGPS);
        if (networkLookup != null) { networkLookup.close(); networkLookup = null; }
        main.removeCallbacks(finishCheck);
        if (signals != null) signals.close();
        if (listener != null) {
            try { gps.removeUpdates(listener); } catch (RuntimeException ignored) {}
            listener = null;
            searchEnd = SystemClock.elapsedRealtimeNanos();
            Recorder.endBurst();
            long used = searchEnd / 1000000 - listeningAt;
            gpsMs += used;
            if (reason == AssistPacket.NO_FIX) detail = (int)((used+500)/1000);
            // Keep the original reservation on a crash, error or incomplete write.
            if (budget != null && used < budget.duration && reason != AssistPacket.FAULT)
                book(budget.book(used));
        }
        budget = null;
    }
    private Events.Row event(String type) {
        return Events.at(type).v("id", Integer.toUnsignedLong(request.id)).v("kind", request.kind);
    }
    private void respond() {
        if (ending || link == null) return;
        releaseGPS();
        ending = true;
        pump();
    }
    private void pump() {
        if (signalWrite || (rolling != null && rolling.count != 0) || link == null || stopping) return;
        long now = SystemClock.elapsedRealtime();
        SignalOutbox out = signals == null ? null : signals.outbox;
        // If a slow link ages the last sample out of the short reply,
        // deliver it with the original UTC and the full history age.
        if (ending && positions.last != null && !usable(positions.last, now)) {
            if (request.history) queueDated(positions.last, now, !positions.cached);
            positions.last = null;stale = true;
            if (acquired) { acquired = false;reason = AssistPacket.STALE; }
        }
        byte[] p = out == null ? null : out.take(now, false);
        // Finish each position or satellite group first. Keep a margin for the
        // final reply. An interrupted or late batch stays on the sensor queue.
        if (p == null && rolling != null && monitor == Recorder.live && !monitor.stopping
                && now - readNs / 1_000_000 < request.duration + 4200L) {
            byte[] frame = rolling.take(request.id, now);
            if (frame != null) {
                Recorder.link(event("assistRolling").v("endMs", rolling.end).v("blocks", rolling.count)
                        .v("dropped", rolling.dropped).v("packet", Base64.encodeToString(frame, Base64.NO_WRAP)));
                write(frame);return;
            }
        }
        // Keep measured observations ahead of the optional forecast. A slow
        // default-MTU connection must leave time for the final position.
        if (p == null && forecast != null) {
            if (ending && positions.last != null && now - positions.last.getElapsedRealtimeMillis()
                    > request.duration + 4200L) forecast = null;
            else p = forecast.next(mtu);
        }
        // Use spare writes during a search. Finish any started group
        // before the final clock and position, even on an early fix.
        if (p == null && out != null && listener != null && !ending) {
            p = out.take(now, true);
            if (p != null) {
                boolean fix = p[0] == AssistPacket.HISTORY_TIME || p[0] == AssistPacket.NETWORK_TIME;
                ByteBuffer b = ByteBuffer.wrap(p).order(ByteOrder.LITTLE_ENDIAN);
                int offset = fix ? 5 : 10;
                long utc = b.getInt(offset) * 1000L + b.getShort(offset + 4);
                Recorder.link(event("assistRetry").v("position", fix).v("utcMs", utc)
                        .v("sampleMs", now - b.getInt(fix ? 11 : 6)));
            }
        }
        if (p != null) {
            signalWrite = true;cacheWrite = p[0] == AssistPacket.HISTORY_POSITION;
            networkWrite = p[0] == AssistPacket.NETWORK_POSITION;
            write(p);return;
        }
        // Sample the clock after the last raw write has completed.
        if (ending) sendReply(now);
    }
    private void sendReply(long now) {
        Location fix = positions.last;
        long utc = System.currentTimeMillis();
        if (fix != null) {
            long age = now - fix.getElapsedRealtimeMillis();
            second = request.location(fix.getLatitude(), fix.getLongitude(), fix.getAccuracy(),
                    fix.hasSpeed() ? fix.getSpeed() : Float.NaN, fix.hasBearing() ? fix.getBearing() : Float.NaN, age);
            if (second != null) utc = fix.getTime() + age;
            else { positions.last = fix = null;stale = true; }
        }
        String zone = TimeZone.getDefault().getID();
        byte[] clock;
        if (request.kind == AssistPacket.POSITION && second == null) {
            if (reason == AssistPacket.NO_FIX) {
                if (bestRadius > 0) { reason = AssistPacket.WIDE;detail = bestRadius; }
                else if (stale) reason = AssistPacket.STALE;
            }
            deliveryStatus = missed();
            clock = request.miss(utc, zone, reason, detail);
        } else {
            deliveryStatus = request.rollingOnly ? "Motion check" : request.check ? "Checked locations" : "Clock sent";
            clock = request.check ? request.checked(utc, zone, shareNetwork) :
                    request.outcome(utc, zone, second != null, acquired ? AssistPacket.ACQUIRED : reason, detail);
            if (second != null) clock = withMotion(clock, fix);
        }
        if (!pairing) {
            Events.Row sent = event("assistReply").v("utcMs", utc)
                    .v("clock", Base64.encodeToString(clock, Base64.NO_WRAP))
                    .v("reason", fix == null ? reason : 0).v("detail", fix == null ? detail : 0);
            if (request.kind == AssistPacket.POSITION)
                sent.v("acquisition", acquired ? AssistPacket.ACQUIRED : reason);
            if (searchStart != 0) sent.v("startNs", searchStart).v("endNs", searchEnd)
                    .v("reservedMs", window).v("extendedSearch", extendedSearch);
            if (fix != null) sent.v("fixNs", fix.getElapsedRealtimeNanos()).v("cached", positions.cached)
                    .v("accuracyM", fix.getAccuracy()).v("position", Base64.encodeToString(second, Base64.NO_WRAP));
            if (signals != null) sent.v("writes", signals.outbox.writes).v("skipped", signals.outbox.skipped)
                    .v("retries", signals.outbox.retries)
                    .v("navSV", Integer.bitCount(signals.heard));
            if (forecast != null) {
                sent.v("forecastUtc", forecast.utc).v("issuedUtc", forecast.issued())
                        .v("records", forecast.count).v("mtu", mtu);
                // The public branch changes daily. Retain the exact predictions
                // for a later replay alongside the separate write result.
                if (Recorder.live != null)
                    sent.v("forecastCasic", Base64.encodeToString(forecast.snapshot(), Base64.NO_WRAP));
            }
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
        exchanging = false;
        main.removeCallbacks(timeout);main.removeCallbacks(checkBond);
        releaseGPS();stopScan();
        if (signals != null) {
            signals.outbox.disconnect();
            if (!replied && positions.last != null)
                pending.keepFix(positions.last.getElapsedRealtimeMillis(), asHistory(positions.last));
        }
        if (callbackNs != 0) {
            Events.Row trace = Events.at("assistTransport").v("callbackNs", callbackNs)
                    .v("gatt", gattResult).v("timeout", timedOut).v("ack", request != null && replied);
            if (connectNs != 0) trace.v("connectNs", connectNs);
            if (servicesNs != 0) trace.v("servicesNs", servicesNs);
            if (request != null) trace.v("readNs", readNs).v("id", Integer.toUnsignedLong(request.id));
            Recorder.link(trace);
        }
        callbackNs = connectNs = servicesNs = readNs = 0;
        gattResult = 0;timedOut = false;
        if (!pairing && request != null)
            Recorder.link(event("assistEnd").v("ack", replied).v("pending", pending.size())
                    .v("dropped", pending.dropped));
        // Queue the closing transport records first. The last boundary also closes the log.
        // A gauge reading has arrived even if the receipt failed. Its index absorbs retries.
        if (request != null && monitor != null && monitor.linkedTest &&
                (request.night != null || (request.canStartNight && replied)))
            Recorder.nightReading(monitor, request);
        main.removeCallbacks(mtuTimeout);
        signals = null; forecast = null; mtu = 23;
        rolling = null;monitor = null;
        ending = signalWrite = cacheWrite = networkWrite = waitingMtu = false;
        lastNetwork = -1;
        BluetoothGatt old = link;link = null;request = null;firstRead = null;positions = null;second = null;data = null;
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
