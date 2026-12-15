// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.app.job.*;
import android.content.ComponentName;
import android.content.Context;
import android.net.Network;
import android.os.Handler;
import android.os.Looper;
import android.util.AtomicFile;
import org.json.JSONObject;
import java.io.*;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.ZoneId;
import java.time.format.DateTimeFormatter;
import java.util.concurrent.Executors;
import java.util.concurrent.ExecutorService;
import javax.net.ssl.HttpsURLConnection;

/** Download the same two public files for every rider. Keep network I/O off the Assist looper. */
public final class OrbitJob extends JobService {
    private static final String BASE = "https://raw.githubusercontent.com/badriram/open-extended-ephemeris/ephemeris-data/gps-7d";
    private static final int JOB = 7281;
    private static final ExecutorService worker = Executors.newSingleThreadExecutor();
    private static volatile OrbitForecast cache;
    private static long checked, attempted;
    private static boolean loaded;
    private final Handler main = new Handler(Looper.getMainLooper());
    private JobParameters current;

    static OrbitForecast.Transfer transfer(int id) {
        OrbitForecast f = cache;
        return f == null ? null : f.at(System.currentTimeMillis()/1000, id);
    }
    static String status() {
        OrbitForecast f = cache;
        if (f == null) return "";
        long end = f.start + OrbitForecast.WEEK;
        if (System.currentTimeMillis()/1000 >= end) return " · Forecast expired";
        return " · GPS forecast to " + DateTimeFormatter.ofPattern("d MMM HH:mm")
                .withZone(ZoneId.systemDefault()).format(Instant.ofEpochSecond(end));
    }
    static void enable(Context context) {
        Context app = context.getApplicationContext();
        if (Assist.saved(app) == null) return;
        worker.execute(() -> {
            JobScheduler scheduler = app.getSystemService(JobScheduler.class);
            try {
                if (scheduler.getPendingJob(JOB) == null)
                    scheduler.schedule(new JobInfo.Builder(JOB, new ComponentName(app, OrbitJob.class))
                            .setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY).setPersisted(true)
                            .setPeriodic(86400000L, 3600000L).build());
            } catch (RuntimeException ignored) { /* Initial refresh and offline cache remain available. */ }
            // The first pairing can be offline. Ask Android for one retry
            // when a network returns, ahead of the daily schedule.
            if (!refresh(app, null) && Assist.saved(app) != null) {
                try {
                    if (scheduler.getPendingJob(JOB+1) == null)
                        scheduler.schedule(new JobInfo.Builder(JOB+1, new ComponentName(app, OrbitJob.class))
                                .setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY).setPersisted(true)
                                .setBackoffCriteria(300000, JobInfo.BACKOFF_POLICY_EXPONENTIAL).build());
                } catch (RuntimeException ignored) { /* The daily job can retry. */ }
            }
        });
    }
    static void disable(Context context) {
        context.getSystemService(JobScheduler.class).cancel(JOB);
        context.getSystemService(JobScheduler.class).cancel(JOB+1);
    }
    @Override public boolean onStartJob(JobParameters args) {
        current = args;
        Network network = args.getNetwork();
        worker.execute(() -> {
            boolean ok = refresh(getApplicationContext(), network);
            main.post(() -> {
                if (current == args) { current = null; jobFinished(args, !ok); }
            });
        });
        return true;
    }
    @Override public boolean onStopJob(JobParameters args) {
        if (current == args) current = null;
        return true;
    }
    private static byte[] download(Network network, String suffix, int limit) throws IOException {
        URL url = new URL(BASE + suffix);
        HttpsURLConnection c = (HttpsURLConnection)(network == null ? url.openConnection() : network.openConnection(url));
        try {
            c.setInstanceFollowRedirects(false);
            c.setConnectTimeout(12000); c.setReadTimeout(15000);
            if (c.getResponseCode() != 200) throw new IOException();
            try (InputStream in = c.getInputStream()) {
                byte[] bytes = in.readNBytes(limit+1);
                if (bytes.length > limit) throw new IOException();
                return bytes;
            }
        } finally { c.disconnect(); }
    }
    private static boolean refresh(Context app, Network network) {
        if (Assist.saved(app) == null) return true;
        AtomicFile file = new AtomicFile(new File(app.getFilesDir(), "gps-week.bin"));
        if (!loaded) {
            loaded = true;
            try (DataInputStream in = new DataInputStream(new BufferedInputStream(file.openRead()))) {
                long last = in.readLong(), start = in.readLong();
                cache = new OrbitForecast(start, in.readNBytes(OrbitForecast.MAX_BYTES+1));
                checked = last;
            } catch (IOException | RuntimeException ignored) { /* An empty cache starts a fresh download. */ }
        }
        long now = System.currentTimeMillis()/1000;
        if (cache != null && now >= checked && now-checked < 20*3600 && now < cache.start+OrbitForecast.WEEK) return true;
        if (network == null && now >= attempted && now-attempted < 300) return false;
        attempted = now;
        try {
            JSONObject meta = new JSONObject(new String(download(network, ".json", 16384), StandardCharsets.UTF_8));
            long start = Instant.parse(meta.getString("prediction_starts")).getEpochSecond();
            long end = Instant.parse(meta.getString("valid_until")).getEpochSecond();
            int size = meta.getInt("casic_bytes");
            if (end != start+OrbitForecast.WEEK || start > now+300 || end <= now || size <= 0
                    || size > OrbitForecast.MAX_BYTES || (cache != null && start < cache.start)) return false;
            if (cache != null && cache.start == start) { checked = now; return true; }
            byte[] binary = download(network, "-casic.bin", size);
            if (binary.length != size) return false;
            OrbitForecast fresh = new OrbitForecast(start, binary);
            FileOutputStream out = file.startWrite();
            try {
                DataOutputStream data = new DataOutputStream(out);
                data.writeLong(now); data.writeLong(start); data.write(binary);
                file.finishWrite(out);
            } catch (IOException e) { file.failWrite(out); throw e; }
            cache = fresh; checked = now;
            return true;
        } catch (Exception e) { return false; } // A failed refresh keeps the last verified week.
    }
}
