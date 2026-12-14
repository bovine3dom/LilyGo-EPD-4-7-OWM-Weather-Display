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
import java.util.Collections;
import java.util.TimeZone;

/** One filtered scan per travel session. All GATT and location callbacks use the main looper. */
public final class Assist extends Service {
    static final String PAIR = "pair", START = "assist", STOP = "stop_assist", CHANNEL = "badge";
    static final int NOTICE = 27;
    static volatile boolean running, pairing;
    static volatile String status = "";
    private static final long DAY = 12 * 3600_000L;
    private final Handler main = new Handler(Looper.getMainLooper());
    private BluetoothLeScanner scanner;
    private BluetoothDevice device;
    private BluetoothGatt link;
    private BluetoothGattCharacteristic data;
    private LocationManager gps;
    private LocationListener listener;
    private Location best;
    private PowerManager.WakeLock wake;
    private AssistPacket request;
    private byte[] second;
    private boolean scanning, stopping, askedBond;
    private int association, replies, fixes, windows;
    private long started, connectedAt, listeningAt, gpsMs;
    private String address;
    private final Runnable timeout = () -> finish("Badge timed out");
    private final Runnable endGPS = () -> respond(best);
    private final Runnable endDay = () -> stop("Assist finished");
    private final AlarmManager.OnAlarmListener dayAlarm = endDay::run;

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
        if (!pairing) status += " · " + replies + " replies · " + fixes + " fixes · " + windows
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
        started = SystemClock.elapsedRealtime();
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
                // Expire on the elapsed clock across deep sleep, without waking the phone.
                getSystemService(AlarmManager.class).set(AlarmManager.ELAPSED_REALTIME, started + DAY,
                        "RailSidecar:end", dayAlarm, main);
                main.postDelayed(endDay, DAY);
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
        if (SystemClock.elapsedRealtime() - started >= DAY) { endDay.run();return; }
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
        if (SystemClock.elapsedRealtime() - started >= DAY) { endDay.run();return; }
        try {
            if (!pairing && device.getBondState() != BluetoothDevice.BOND_BONDED) {
                stop("Bluetooth bond missing. Forget and pair again.");return;
            }
            int limit = pairing ? 90_000 : 25_000;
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
            if (request.kind == AssistPacket.POSITION) locate();
            else respond(null);
        }
        @Override public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int result) {
            if (link != g || c != data || stopping) return;
            if (result != BluetoothGatt.GATT_SUCCESS) { finish("Badge rejected reply");return; }
            if (second != null) {
                byte[] fix = second;second = null;write(fix);return;
            }
            if (pairing) {
                if (!prefs(Assist.this).edit().putString("address", address).putInt("association", association).commit()) {
                    stop("Could not save pairing");return;
                }
                stop("Paired · Clock sent");return;
            }
            ++replies;
            if (best != null) ++fixes;
            finish(best == null ? "Clock sent" : "Fix sent");
        }
    };

    private boolean reserveGPS() {
        SharedPreferences store = prefs(this);
        int boot = Settings.Global.getInt(getContentResolver(), Settings.Global.BOOT_COUNT, -1);
        if (boot < 0) return false;
        long now = SystemClock.elapsedRealtime();
        boolean same = store.getInt("boot", -1) == boot;
        long[] starts = new long[6];
        for (int i = 0; i < starts.length; ++i) starts[i] = same ? store.getLong("gps" + i, -1) : -1;
        if (!AssistPacket.allowed(now, starts)) return false;
        SharedPreferences.Editor e = store.edit().putInt("boot", boot);
        for (int i = 1; i < starts.length; ++i) e.putLong("gps" + (i - 1), starts[i]);
        return e.putLong("gps5", now).commit();
    }
    private static boolean usable(Location fix, long now) {
        return fix != null && !fix.isMock() && fix.hasAccuracy() && fix.getAccuracy() > 0 && fix.getAccuracy() <= 60
                && fix.getElapsedRealtimeMillis() <= now && now - fix.getElapsedRealtimeMillis() <= 5000
                && fix.getTime() >= 1577836800000L && fix.getTime() < 2147483647000L;
    }
    private void locate() {
        try {
            long now = SystemClock.elapsedRealtime();
            Location cached = gps.getLastKnownLocation(LocationManager.GPS_PROVIDER);
            if (usable(cached, now)) { respond(cached);return; }
            int charge = getSystemService(BatteryManager.class).getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
            if (charge < 15 || request.duration < 1 || !gps.isProviderEnabled(LocationManager.GPS_PROVIDER)
                    || !reserveGPS()) { respond(null);return; }
            update("Looking for a fix");
            ++windows;
            listener = new LocationListener() {
                @Override public void onLocationChanged(Location fix) {
                    if (listener != this || link == null || stopping) return;
                    long tick = SystemClock.elapsedRealtime();
                    if (tick - listeningAt >= request.duration) { respond(best);return; }
                    if (!usable(fix, tick)) return;
                    if (!usable(best, tick) || fix.getAccuracy() <= best.getAccuracy()) best = fix;
                    if (fix.getAccuracy() <= request.target) respond(fix);
                }
            };
            listeningAt = SystemClock.elapsedRealtime();
            gps.requestLocationUpdates(LocationManager.GPS_PROVIDER, new LocationRequest.Builder(1000)
                    .setQuality(LocationRequest.QUALITY_HIGH_ACCURACY).setDurationMillis(request.duration).build(),
                    getMainExecutor(), listener);
            main.postDelayed(endGPS, request.duration);
        } catch (RuntimeException e) { respond(null); }
    }
    private void releaseGPS() {
        main.removeCallbacks(endGPS);
        if (listener == null) return;
        gpsMs += SystemClock.elapsedRealtime() - listeningAt;
        try { gps.removeUpdates(listener); } catch (RuntimeException ignored) {}
        listener = null;
    }
    private void respond(Location fix) {
        releaseGPS();
        long now = SystemClock.elapsedRealtime();
        best = usable(fix, now) ? fix : null;
        long utc = System.currentTimeMillis();
        if (best != null) {
            long age = now - best.getElapsedRealtimeMillis();
            second = request.location(best.getLatitude(), best.getLongitude(), best.getAccuracy(),
                    best.hasSpeed() ? best.getSpeed() : Float.NaN, best.hasBearing() ? best.getBearing() : Float.NaN, age);
            if (second != null) utc = best.getTime() + age;
            else best = null;
        }
        write(request.clock(utc, TimeZone.getDefault().getID(), second != null));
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
        getSystemService(AlarmManager.class).cancel(dayAlarm);
        if (pairing && !prefs(this).contains("address")) remove(this, association);
        running = pairing = false;
        stopForeground(STOP_FOREGROUND_REMOVE);
        super.onDestroy();
    }
}
