// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.Manifest;
import android.app.*;
import android.bluetooth.BluetoothManager;
import android.bluetooth.le.ScanFilter;
import android.companion.*;
import android.content.*;
import android.content.pm.PackageManager;
import android.graphics.*;
import android.graphics.drawable.*;
import android.location.LocationManager;
import android.net.Uri;
import android.os.*;
import android.provider.Settings;
import android.text.format.Formatter;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.time.*;
import java.time.format.DateTimeFormatter;
import java.util.*;

public final class MainActivity extends Activity {
    static final int MINT = 0xff73e4bf;
    private static final int BG = 0xff0b1920, PANEL = 0xff142b34, WHITE = 0xfff0f7f6,
            SOFT = 0xffabc3cb, WARM = 0xffffce8c, RED = 0xffffa599;
    private static final int LOCATION = 1, NOTICE = 2, EXPORT = 3, NEARBY = 4, CHOOSE = 5;
    private final Handler ui = new Handler(Looper.getMainLooper());
    private LinearLayout files, stats;
    private TextView subtitle, duration, signals, epochs, fixes, message, primary, mark, trial;
    private SkyPlot plot;
    private TextView assist, badge, forget, overnight;
    private boolean choosing, resumed;
    private AssociationInfo pendingBadge;
    private boolean wasActive, starting;
    private String recordMode = Recorder.START;
    private boolean network, motion, continuousMotion, monitor, shareRolling;
    private String selected;
    private static volatile boolean exporting;
    private final Runnable refresh = new Runnable() {
        @Override public void run() { render(); ui.postDelayed(this, 1000); }
    };

    private int dp(int n) { return Math.round(n * getResources().getDisplayMetrics().density); }
    private LinearLayout box(int orientation) {
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(orientation);
        l.setGravity(Gravity.CENTER_VERTICAL);
        return l;
    }
    private void add(LinearLayout parent, View child, int margin) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.topMargin = dp(margin);
        parent.addView(child, lp);
    }
    private void cell(LinearLayout parent, View child, float share, int gap) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, -2, share);
        lp.leftMargin = dp(gap);
        parent.addView(child, lp);
    }
    private TextView text(String content, int size, int color, boolean bold) {
        TextView v = new TextView(this);
        v.setText(content);
        v.setTextColor(color);
        v.setTextSize(size);
        if (bold) v.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return v;
    }
    private GradientDrawable fill(int color, int radius) {
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(color);
        bg.setCornerRadius(dp(radius));
        return bg;
    }
    private void tint(TextView v, int bg, int fg) {
        v.setBackground(new RippleDrawable(android.content.res.ColorStateList.valueOf(0x441d8c88),
                fill(bg, 18), null));
        v.setTextColor(fg);
    }
    private TextView action(String label, View.OnClickListener tap) {
        TextView v = new Button(this);
        v.setAllCaps(false);
        v.setText(label);
        v.setGravity(Gravity.CENTER);
        v.setTextSize(15);
        v.setMinWidth(0);
        v.setMinHeight(dp(52));
        v.setPadding(dp(12), dp(10), dp(12), dp(10));
        tint(v, PANEL, MINT);
        v.setOnClickListener(tap);
        return v;
    }
    private TextView counter(LinearLayout parent, String label) {
        LinearLayout col = box(LinearLayout.VERTICAL);
        TextView n = text("—", 24, WHITE, true);
        n.setGravity(Gravity.CENTER);
        n.setFontFeatureSettings("tnum");
        add(col, n, 0);
        TextView name = text(label, 13, SOFT, false);
        name.setGravity(Gravity.CENTER);
        add(col, name, 1);
        cell(parent, col, 1, 0);
        return n;
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        OrbitJob.enable(this);
        if (saved != null) {
            selected = saved.getString("selected");
            recordMode = saved.getString("recordMode", Recorder.START);
            network = saved.getBoolean(Recorder.NETWORK);
            motion = saved.getBoolean(Recorder.MOTION);
            continuousMotion = saved.getBoolean(Recorder.CONTINUOUS_MOTION);
            monitor = saved.getBoolean(Recorder.MONITOR);
            shareRolling = saved.getBoolean(Recorder.SHARE_ROLLING);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(BG);
        scroll.setClipToPadding(false);
        scroll.setOnApplyWindowInsetsListener((v, bars) -> {
            Insets safe = bars.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            int side = Math.max(dp(20), (getResources().getDisplayMetrics().widthPixels - dp(500)) / 2);
            v.setPadding(safe.left + side, safe.top + dp(18), safe.right + side, safe.bottom + dp(28));
            return bars;
        });
        LinearLayout main = box(LinearLayout.VERTICAL);
        scroll.addView(main, new ScrollView.LayoutParams(-1,-2));
        LinearLayout top = box(LinearLayout.HORIZONTAL);
        cell(top, text("Rail Sidecar", 25, WHITE, true), 1, 0);
        duration = text("", 17, MINT, true);
        duration.setFontFeatureSettings("tnum");
        top.addView(duration);
        add(main, top, 0);
        subtitle = text("", 15, SOFT, false);
        add(main, subtitle, 6);
        plot = new SkyPlot(this);
        int height = Math.min(dp(256), (int)(getResources().getDisplayMetrics().heightPixels * .29));
        main.addView(plot, new LinearLayout.LayoutParams(-1, Math.max(height, dp(155))));
        stats = box(LinearLayout.HORIZONTAL);
        stats.setBackground(fill(PANEL, 18));
        stats.setPadding(dp(3), dp(13), dp(3), dp(13));
        signals = counter(stats, "Raw signals");
        epochs = counter(stats, "Raw epochs");
        fixes = counter(stats, "GPS fixes");
        add(main, stats, 8);
        message = text("", 14, SOFT, false);
        message.setGravity(Gravity.CENTER);
        add(main, message, 14);
        LinearLayout controls = box(LinearLayout.HORIZONTAL);
        primary = action("Start recording", v -> {
            if (Recorder.live != null) { send(Recorder.STOP);return; }
            recordMode = Recorder.START;
            network = motion = continuousMotion = monitor = shareRolling = false;
            recordingOptions();
        });
        tint(primary, MINT, BG);
        mark = action("Mark", v -> {
            send(Recorder.MARK);
            Toast.makeText(this, "Time marked", Toast.LENGTH_SHORT).show();
        });
        mark.setContentDescription("Mark this time in the log");
        cell(controls, primary, 2, 0);
        cell(controls, mark, 1, 10);
        add(main, controls, 16);
        trial = action("Test short GPS requests", v ->
                new AlertDialog.Builder(this).setTitle("Test short GPS requests")
                        .setMessage("Sample GPS for 15 seconds at a time, at least 10 minutes apart. "
                                + "Save new fixes, raw signals, the age of the last fix and battery readings "
                                + "on this phone. The test stops after 72 samples. You can stop it earlier.")
                        .setNegativeButton("Cancel", null)
                        .setPositiveButton("Start test", (d, i) -> { recordMode = Recorder.TEST; requestStart(); })
                        .show());
        LinearLayout phone = box(LinearLayout.HORIZONTAL);
        assist = action("Pair badge", v -> {
            if (Assist.running) {
                startService(new Intent(this, Assist.class).setAction(Assist.STOP));
            } else if (Assist.saved(this) != null) {
                CheckBox provider = new CheckBox(this);
                provider.setText("Share network location with the badge");
                provider.setChecked(Assist.prefs(this).getBoolean(Assist.SHARE_NETWORK, false));
                LinearLayout options = box(LinearLayout.VERTICAL);
                options.setPadding(dp(20), dp(6), dp(20), dp(6));
                options.addView(provider);
                TextView hint = new TextView(this);
                hint.setText("Includes older positions from Wi-Fi and cell towers. One lookup per GPS search can use mobile data.");
                options.addView(hint);
                new AlertDialog.Builder(this).setTitle("Start Assist?").setView(options)
                        .setMessage("Share time, GPS fixes and satellite measurements with your paired badge. "
                                + "GPS searches can use 90 seconds per hour. "
                                + "A daily GPS forecast uses about 222 kB over Wi-Fi or mobile data. "
                                + "Automatic searches can use up to 25 seconds each. Manual searches can use up to 45 seconds. "
                                + (Recorder.live == null ? "Use the notification to stop."
                                        : "Recording continues and includes the badge exchanges."))
                        .setPositiveButton("Start Assist", (d, i) -> {
                            Assist.prefs(this).edit().putBoolean(Assist.SHARE_NETWORK, provider.isChecked()).apply();
                            requestAssist();
                        })
                        .setNegativeButton("Cancel", null).show();
            } else {
                new AlertDialog.Builder(this).setTitle("Pair Rail S3")
                        .setMessage("Rail Sidecar downloads a daily GPS forecast over Wi-Fi or mobile data. "
                                + "On the badge, open Settings → Bluetooth → Pair. "
                                + "Select Rail S3 here. Confirm only if the six digits match on both screens.")
                        .setPositiveButton("Find badge", (d, i) -> requestAssist())
                        .setNegativeButton("Cancel", null).show();
            }
        });
        forget = action("Forget", v -> new AlertDialog.Builder(this).setTitle("Forget Rail S3?")
                .setMessage("Remove this badge from Rail Sidecar. Then forget Rail S3 in Android Bluetooth settings "
                        + "and forget the phone on the badge.")
                .setPositiveButton("Forget", (d, i) -> {
                    Assist.forget(this);
                    startActivity(new Intent(Settings.ACTION_BLUETOOTH_SETTINGS));
                }).setNegativeButton("Cancel", null).show());
        cell(phone, assist, 2, 0);cell(phone, forget, 1, 10);
        add(main, phone, 10);
        badge = text("", 14, SOFT, false);
        badge.setGravity(Gravity.CENTER);
        add(main, badge, 8);
        add(main, trial, 10);
        overnight = action("Overnight battery test", v -> batteryTest());
        add(main, overnight, 10);
        add(main, text("Recordings", 20, WHITE, true), 26);
        files = box(LinearLayout.VERTICAL);
        add(main, files, 4);
        setContentView(scroll);
    }

    private void batteryTest() {
        boolean linked = Assist.running;
        String note = linked ? "Unplug both devices. Start with at least 70% on the badge. "
                + "Then tap Settings → Bluetooth → Sync clock on the badge and lock the phone.\n\n"
                + "Leave the badge on that page. It compares motion on the phone with sends every 120 and 60 seconds. "
                + "It sleeps after four hours. Use badge firmware with overnight testing."
                : "Unplug the phone, tap Start and lock the screen. Leave the phone still.\n\n"
                + "After a settling period, train motion switches off, on, on and off for about an hour each. "
                + "Android can delay each switch.";
        new AlertDialog.Builder(this).setTitle(linked ? "Overnight with badge" : "Overnight · Phone only")
                .setMessage(note + "\n\nSidecar skips GPS and saves the result automatically."
                        + (linked ? " Assist stops with the test." : ""))
                .setNegativeButton("Cancel", null)
                .setPositiveButton("Start", (d, i) -> {
                    recordMode = linked ? Recorder.LINK_TEST : Recorder.NIGHT;
                    requestStart();
                }).show();
    }

    private void recordingOptions() {
        LinearLayout content = box(LinearLayout.VERTICAL);
        content.setPadding(dp(22), dp(6), dp(22), dp(6));
        boolean linked = Assist.running;
        RadioGroup modes = new RadioGroup(this);
        RadioButton bursts = new RadioButton(this), continuous = new RadioButton(this);
        bursts.setText("Requests only");
        continuous.setText("Continuous GPS · higher battery use");
        CheckBox locations = new CheckBox(this);
        if (linked) {
            modes.addView(bursts);
            modes.addView(continuous);
            bursts.setChecked(true);
            add(content, modes, 2);
            locations.setText("Network location");
            add(content, locations, 6);
            add(content, text("Include older positions. A lookup per GPS search can use mobile data.", 14, SOFT, false), 0);
        } else {
            add(content, text("Record GPS and raw satellite data every second.", 15, SOFT, false), 2);
        }
        add(content, text("Phone motion", 16, MINT, true), 16);
        RadioGroup timing = new RadioGroup(this);
        RadioButton off = new RadioButton(this), searches = new RadioButton(this), whole = new RadioButton(this);
        RadioButton batched = new RadioButton(this);
        off.setText("Off");
        batched.setText("Train motion · batched");
        searches.setText("During Assist searches");
        whole.setText("Whole recording · 25 Hz");
        timing.addView(off);
        timing.addView(batched);
        if (linked) timing.addView(searches);
        timing.addView(whole);
        off.setChecked(true);
        add(content, timing, 2);
        add(content, text((linked ? "Train motion shares rolling and quiet periods with the badge. "
                : "Train motion records rolling and quiet periods on this phone. ")
                + "It lets the phone sleep. Whole recording keeps the processor awake.", 14, SOFT, false), 0);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(content);
        new AlertDialog.Builder(this).setTitle(linked ? "Record with Assist" : "Start recording").setView(scroll)
                .setPositiveButton("Record", (d, i) -> {
                    recordMode = bursts.isChecked() ? Recorder.BURSTS : Recorder.START;
                    network = locations.isChecked();
                    monitor = batched.isChecked();
                    shareRolling = monitor && linked;
                    continuousMotion = whole.isChecked();
                    motion = continuousMotion || searches.isChecked();
                    requestStart();
                }).setNegativeButton("Cancel", null).show();
    }

    @Override public void onResume() {
        super.onResume();
        listSessions();
        resumed = true;
        startPendingPair();
        ui.post(refresh);
    }
    @Override public void onPause() {
        resumed = false;
        ui.removeCallbacks(refresh);
        super.onPause();
    }
    @Override protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        out.putString("selected", selected);
        out.putString("recordMode", recordMode);
        out.putBoolean(Recorder.NETWORK, network);
        out.putBoolean(Recorder.MOTION, motion);
        out.putBoolean(Recorder.CONTINUOUS_MOTION, continuousMotion);
        out.putBoolean(Recorder.MONITOR, monitor);
        out.putBoolean(Recorder.SHARE_ROLLING, shareRolling);
    }

    private boolean allowed(String permission) {
        return checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }
    private String[] assistPermissions() {
        if (Assist.saved(this) == null)
            return new String[]{Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH_SCAN,
                    Manifest.permission.POST_NOTIFICATIONS};
        return new String[]{Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH_SCAN,
                Manifest.permission.POST_NOTIFICATIONS, Manifest.permission.ACCESS_COARSE_LOCATION,
                Manifest.permission.ACCESS_FINE_LOCATION};
    }

    private void requestAssist() {
        Recorder.Live log = Recorder.live;
        if (choosing || Assist.running || starting || (log != null &&
                (log.stopping || log.trial || log.night || Assist.saved(this) == null))) return;
        String[] permissions = assistPermissions();
        for (String p : permissions) if (!allowed(p)) {
            requestPermissions(permissions, NEARBY);
            return;
        }
        BluetoothManager manager = getSystemService(BluetoothManager.class);
        if (manager == null || manager.getAdapter() == null || !manager.getAdapter().isEnabled()) {
            Assist.status = "Switch on Bluetooth and try again.";return;
        }
        if (!getSystemService(LocationManager.class).isLocationEnabled()) {
            startActivity(new Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS));return;
        }
        if (Assist.saved(this) != null) {
            startLink(new Intent(this, Assist.class).setAction(Assist.START));return;
        }
        CompanionDeviceManager cdm = getSystemService(CompanionDeviceManager.class);
        if (cdm == null) { Assist.status = "Android companion setup unavailable.";return; }
        ScanFilter match = new ScanFilter.Builder().setServiceUuid(new ParcelUuid(AssistPacket.SERVICE)).build();
        AssociationRequest request = new AssociationRequest.Builder().addDeviceFilter(
                new BluetoothLeDeviceFilter.Builder().setScanFilter(match).build()).build();
        choosing = true;
        Assist.status = "Looking for Rail S3…";
        try {
            cdm.associate(request, getMainExecutor(), new CompanionDeviceManager.Callback() {
                @Override public void onAssociationPending(IntentSender chooser) {
                    try { startIntentSenderForResult(chooser, CHOOSE, null, 0, 0, 0); }
                    catch (IntentSender.SendIntentException e) { onFailure("Check Bluetooth and try again."); }
                }
                @Override public void onAssociationCreated(AssociationInfo info) {
                    choosing = false;
                    if (isDestroyed() || info.getDeviceMacAddress() == null) {
                        Assist.remove(MainActivity.this, info.getId());return;
                    }
                    pendingBadge = info;
                    startPendingPair();
                }
                @Override public void onFailure(CharSequence error) {
                    choosing = false;
                    Assist.status = "Pairing stopped. Check Bluetooth and Location, then try again.";
                }
            });
        } catch (RuntimeException e) { choosing = false;Assist.status = "Check Nearby devices access."; }
    }
    private void startPendingPair() {
        if (!resumed || pendingBadge == null) return;
        AssociationInfo info = pendingBadge;
        pendingBadge = null;
        startLink(new Intent(this, Assist.class).setAction(Assist.PAIR)
                .putExtra("address", info.getDeviceMacAddress().toString().toUpperCase(Locale.ROOT))
                .putExtra("association", info.getId()));
    }
    private void startLink(Intent command) {
        try { startForegroundService(command); }
        catch (RuntimeException e) {
            Assist.remove(this, command.getIntExtra("association", -1));
            Assist.status = "Keep Rail Sidecar open and try again.";
        }
    }

    private void requestStart() {
        if (starting || Recorder.live != null || choosing || pendingBadge != null ||
                (Assist.running && (Assist.pairing || Recorder.TEST.equals(recordMode))) ||
                (Recorder.BURSTS.equals(recordMode) && !Assist.running)) return;
        if (Recorder.NIGHT.equals(recordMode) || Recorder.LINK_TEST.equals(recordMode)) {
            if (Recorder.LINK_TEST.equals(recordMode) != Assist.running) return;
            String warning = Overnight.check(this, true);
            if (warning != null) { Toast.makeText(this, warning, Toast.LENGTH_LONG).show(); return; }
        }
        Recorder.problem = null;
        if (!allowed(Manifest.permission.ACCESS_FINE_LOCATION)) {
            requestPermissions(new String[]{Manifest.permission.ACCESS_FINE_LOCATION,
                    Manifest.permission.ACCESS_COARSE_LOCATION}, LOCATION);
            return;
        }
        if (!allowed(Manifest.permission.POST_NOTIFICATIONS)) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, NOTICE);
            return;
        }
        NotificationManager n = getSystemService(NotificationManager.class);
        n.createNotificationChannel(Recorder.channel());
        if (!n.areNotificationsEnabled() || n.getNotificationChannel(Recorder.CHANNEL).getImportance()
                == NotificationManager.IMPORTANCE_NONE) {
            settings("Enable recording notifications to keep the stop control available.");
            return;
        }
        if (!getSystemService(LocationManager.class).isProviderEnabled(LocationManager.GPS_PROVIDER)) {
            startActivity(new Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS));
            Recorder.problem = "Switch on Location, then tap Start recording.";
            return;
        }
        starting = true;
        render();
        send(recordMode);
        ui.postDelayed(() -> { starting = false; if (!isDestroyed()) render(); }, 1800);
    }
    private void send(String action) {
        Intent command = new Intent(this, Recorder.class).setAction(action);
        if (Recorder.START.equals(action) || Recorder.BURSTS.equals(action))
            command.putExtra(Recorder.NETWORK, network).putExtra(Recorder.MOTION, motion)
                    .putExtra(Recorder.CONTINUOUS_MOTION, continuousMotion).putExtra(Recorder.MONITOR, monitor)
                    .putExtra(Recorder.SHARE_ROLLING, shareRolling);
        try {
            if (Recorder.isStart(action)) startForegroundService(command);
            else startService(command);
        } catch (RuntimeException e) {
            Recorder.problem = "Open Rail Sidecar and try again.";
        }
    }
    private void settings(String why) {
        new AlertDialog.Builder(this).setMessage(why).setNegativeButton("Cancel", null)
                .setPositiveButton("App settings", (d, i) -> startActivity(new Intent(
                        Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + getPackageName()))))
                .show();
    }
    @Override public void onRequestPermissionsResult(int code, String[] names, int[] grants) {
        super.onRequestPermissionsResult(code, names, grants);
        if (grants.length == 0) return;
        if (code == NEARBY) {
            for (String p : assistPermissions()) if (!allowed(p)) {
                settings("Allow Nearby devices and notifications for pairing. Assist also needs precise location.");return;
            }
            requestAssist();return;
        }
        if (code == LOCATION && !allowed(Manifest.permission.ACCESS_FINE_LOCATION))
            settings("Choose precise location while using the app to record satellite timing.");
        else if (code == NOTICE && !allowed(Manifest.permission.POST_NOTIFICATIONS))
            settings("Allow notifications to keep the stop control available.");
        else if (code == LOCATION || code == NOTICE) requestStart();
    }

    private static String hms(long seconds) {
        return String.format(Locale.ROOT,"%02d:%02d:%02d", seconds/3600, seconds/60%60, seconds%60);
    }

    private void render() {
        Recorder.Live s = Recorder.live;
        boolean closing = s != null && s.finalized;
        if (closing) s = null; // Export stays available while Android releases the receiver.
        if (wasActive != (s != null)) {
            wasActive = s != null;
            starting = false;
            tint(primary, wasActive ? RED : MINT, BG);
            listSessions();
        }
        boolean linked = Assist.saved(this) != null, active = Assist.running;
        boolean idle = s == null && !closing && !starting;
        boolean combined = active && !Assist.pairing && s != null && !s.trial;
        boolean night = s != null && s.night;
        boolean linkVisible = idle || (linked && s != null && !s.trial && !night && !s.stopping);
        assist.setVisibility(linkVisible ? View.VISIBLE : View.GONE);
        assist.setEnabled(!choosing && pendingBadge == null);
        assist.setText(active ? (Assist.pairing ? "Cancel pairing" : "Stop Assist") : linked ? "Start Assist" : "Pair badge");
        forget.setVisibility(idle && linked && !active ? View.VISIBLE : View.GONE);
        String state = Assist.status + (linked ? OrbitJob.status() : "");
        badge.setText(state.startsWith(" · ") ? state.substring(3) : state);
        badge.setVisibility(linkVisible && !state.isEmpty() ? View.VISIBLE : View.GONE);
        trial.setVisibility(idle && !active && !choosing ? View.VISIBLE : View.GONE);
        overnight.setVisibility(idle && !Assist.pairing && !choosing ? View.VISIBLE : View.GONE);
        overnight.setText(active ? "Overnight with badge" : "Overnight battery test");
        mark.setVisibility(s == null || night ? View.GONE : View.VISIBLE);
        primary.setVisibility(Assist.pairing ? View.GONE : View.VISIBLE);
        stats.setVisibility(night || (active && s == null) ? View.GONE : View.VISIBLE);
        plot.setVisibility(night ? View.GONE : View.VISIBLE);
        tint(assist, active ? RED : linked ? MINT : PANEL, active ? BG : linked ? BG : MINT);
        primary.setEnabled(!Assist.pairing && !choosing && pendingBadge == null && !starting && !closing &&
                (s == null || !s.stopping));
        mark.setEnabled(s != null && !s.stopping && !s.starting);
        if (s == null) {
            duration.setText("");
            if (active) {
                subtitle.setText(Assist.pairing ? "Pairing with Rail S3" : "Assisting Rail S3");
                primary.setText(starting ? "Starting…" : "Record with Assist");
                message.setTextColor(Recorder.problem == null ? SOFT : WARM);
                message.setText(Assist.pairing ? "Check both screens before you confirm."
                        : Recorder.problem != null ? Recorder.problem
                        : "Lock the screen. The badge asks for a fix when it needs one.");
                plot.show(null, false);
                return;
            }
            primary.setText(closing ? "Closing receiver…" : starting ? "Starting…" : "Start recording");
            subtitle.setText("Satellite timing and GPS fixes");
            message.setTextColor(Recorder.problem == null ? SOFT : WARM);
            message.setText(Recorder.problem != null ? Recorder.problem : "Keep recording with the screen locked.\nLogs stay on this phone until you export.");
            plot.show(null, false);
            signals.setText("—"); epochs.setText("—"); fixes.setText("—");
            return;
        }
        long now = SystemClock.elapsedRealtime();
        duration.setText(hms((now - s.since) / 1000));
        primary.setText(s.stopping ? "Saving…" : "Stop & save");
        if (night) {
            subtitle.setText(s.linkedTest ? "Overnight · Phone + badge" : "Overnight · Phone only");
            message.setTextColor(MINT);
            message.setText(s.nightStatus + (s.train == null ? "" : "\n" + s.monitorStatus(now)));
            return;
        }
        mark.setText(s.marks > 0 ? "Mark  ·  " + s.marks : "Mark");
        boolean fix = s.fixAt != 0 && now - s.fixAt <= 4000;
        boolean raw = s.dataAt != 0 && now - s.dataAt <= 4000;
        signals.setText(s.rawAt != 0 && now - s.rawAt <= 4000 ? String.valueOf(s.signals) : "—");
        epochs.setText(String.valueOf(s.freshEpochs));
        fixes.setText(String.valueOf(s.fixes));
        plot.show(s.skyAt != 0 && now - s.skyAt <= 5000 ? s.sky : null, true);
        if (s.trial) {
            boolean resting = s.nextAt != 0;
            subtitle.setText("GPS test  ·  " + (s.starting ? "Starting…" : resting ? "Resting" : "Sampling for 15 s"));
            message.setTextColor(SOFT);
            long left = Math.max(0, (s.nextAt - now + 999)/1000);
            message.setText(s.useful + " of " + s.attempts + " rated 100 m or better"
                    + (resting ? left == 0 ? "\nWaiting for Android" : "\nNext sample in " + hms(left) + " or later"
                               : "\nLock the screen to test background reception."));
            if (resting) { signals.setText("—"); plot.show(null, false); }
            return;
        }
        String extra = (s.network ? "  ·  " + s.networkFixes + " network positions" : "")
                + (s.monitor ? "\n" + s.monitorStatus(now) : s.continuousMotion ? "  ·  " + s.coverage.status(now)
                        : s.motion ? "  ·  " + s.motionSamples + " motion samples" : "");
        if (s.bursts) {
            subtitle.setText("Requests only  ·  " + (s.sampling ? "Recording GPS" : "Waiting for badge"));
            message.setTextColor(SOFT);
            message.setText(s.attempts + " GPS searches" + extra);
            if (!s.sampling) { signals.setText("—"); plot.show(null, false); }
            return;
        }
        subtitle.setText(!s.enabled ? "Location switched off" : s.starting ? "Starting receiver…"
                : (combined ? "Assist + record" : "Recording") + (fix ? "  ·  GPS fix" : "  ·  Waiting for GPS"));
        message.setTextColor(raw && !s.stalled(now) ? MINT : WARM);
        message.setText(!s.enabled ? "Switch on Location to resume." : s.starting ? "Opening log…"
                : !s.registered ? "Raw timing unavailable. Saving GPS fixes."
                : s.stalled(now) ? "Receiver time stalled. Still recording."
                : raw ? "Receiving raw satellite data" : s.epochs > 0 ? "Raw data paused. Still recording."
                : "Waiting for raw satellite data");
        message.append(extra);
    }

    private void listSessions() {
        files.removeAllViews();
        File[] logs = getFilesDir().listFiles((dir, name) -> name.startsWith("rail-")
                && (name.endsWith(Session.EXT) || name.endsWith(Session.EXT + ".part")));
        if (logs == null) return;
        Arrays.sort(logs, Comparator.reverseOrder());
        Recorder.Live live = Recorder.live;
        if (live != null && live.finalized) live = null;
        for (File file : logs) {
            if (live != null && (file.equals(live.file) || live.file == null && file.getName().endsWith(".part"))) continue;
            String name = file.getName(), title = name;
            long seconds = 0;
            try {
                LocalDateTime stamp = LocalDateTime.parse(name.substring(5,24),
                        DateTimeFormatter.ofPattern("uuuuMMdd-HHmmss-SSS"));
                Instant then = stamp.toInstant(ZoneOffset.UTC);
                title = DateTimeFormatter.ofPattern("d MMM  ·  HH:mm:ss").withZone(ZoneId.systemDefault()).format(then);
                seconds = Math.max(0, (file.lastModified() - then.toEpochMilli()) / 1000);
            } catch (RuntimeException ignored) {}
            LinearLayout row = box(LinearLayout.HORIZONTAL), info = box(LinearLayout.VERTICAL);
            boolean power = name.contains("-power.");
            if (power) title = "Battery · " + title;
            if (name.contains("-trial.")) title = "GPS test  ·  " + title;
            if (name.contains("-requests.")) title = "Assist  ·  " + title;
            add(info, text(title, 16, WHITE, true), 0);
            boolean partial = name.endsWith(".part");
            add(info, text((partial ? "Interrupted  ·  " : "") + hms(seconds) + "  ·  "
                    + Formatter.formatShortFileSize(this, file.length()), 13, partial ? WARM : SOFT, false), 3);
            if (power) {
                String result = getSharedPreferences(Overnight.RESULTS, MODE_PRIVATE).getString(name, null);
                if (result != null) add(info, text(result, 14, MINT, false), 6);
            }
            cell(row, info, 1, 0);
            TextView export = action("Export", v -> export(file));
            export.setEnabled(file.length() > 0);
            row.addView(export);
            TextView more = action("⋮", v -> remove(file));
            more.setContentDescription("Delete " + title);
            more.setTextSize(23);
            tint(more, BG, SOFT);
            row.addView(more, new LinearLayout.LayoutParams(dp(48), -2));
            add(files, row, 12);
        }
        if (files.getChildCount() == 0)
            add(files, text(live == null ? "Saved trips will appear here." : live.night
                    ? "The battery result will appear here automatically." : "Stop to export this recording.", 14, SOFT, false), 6);
    }

    private void remove(File log) {
        if (exporting) return;
        new AlertDialog.Builder(this).setTitle("Delete recording?").setMessage(log.getName())
                .setNegativeButton("Cancel", null).setPositiveButton("Delete", (d, i) -> {
                    if (!exporting && !log.delete()) Toast.makeText(this, "Delete failed", Toast.LENGTH_SHORT).show();
                    else if (!exporting && log.getName().contains("-power."))
                        getSharedPreferences(Overnight.RESULTS, MODE_PRIVATE).edit().remove(log.getName()).apply();
                    listSessions();
                }).show();
    }
    private void export(File log) {
        if (exporting) {
            Toast.makeText(this, "Export in progress", Toast.LENGTH_SHORT).show();
            return;
        }
        selected = log.getName();
        Intent save = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE)
                .setType("application/gzip").putExtra(Intent.EXTRA_TITLE, selected.replace(".part", ""));
        startActivityForResult(save, EXPORT);
    }
    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == CHOOSE && result != RESULT_OK) {
            choosing = false;Assist.status = "Pairing cancelled.";return;
        }
        if (request != EXPORT || result != RESULT_OK || data == null || data.getData() == null || selected == null) return;
        File src = new File(getFilesDir(), selected);
        selected = null;
        Context app = getApplicationContext();
        Uri target = data.getData();
        exporting = true;
        new Thread(() -> {
            boolean ok = false;
            try (InputStream in = new FileInputStream(src);
                 OutputStream out = app.getContentResolver().openOutputStream(target, "w")) {
                if (out == null) throw new IOException();
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) != -1) out.write(buf, 0, n);
                ok = true;
            } catch (IOException | RuntimeException e) { ok = false; }
            exporting = false;
            String note = ok ? "Recording exported" : "Export failed. Original saved on phone.";
            ui.post(() -> Toast.makeText(app, note, Toast.LENGTH_LONG).show());
        }, "Export log").start();
    }
}
