// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.location.*;
import android.os.SystemClock;
import java.util.concurrent.Executor;

/** Send signal groups and cached GPS observations within one Assist request.
 * All callbacks, including GATT acknowledgements, run on the main looper. */
final class AssistSignals {
    private final LocationManager gps;
    private final AssistPacket request;
    private final Runnable pump;
    final SignalOutbox outbox;
    private boolean active;
    private long lastTime = Long.MIN_VALUE, lastSky = -5000;
    int heard;
    final AssistPacket.Acquisition progress = new AssistPacket.Acquisition();

    AssistSignals(LocationManager gps, AssistPacket request, Runnable pump, SignalOutbox.Pending pending) {
        outbox = new SignalOutbox(request, pending);
        this.gps = gps;
        this.request = request;
        this.pump = pump;
    }

    private void add(long at, byte[][] parts) {
        if (outbox.add(at, parts)) pump.run();
    }

    private final GnssNavigationMessage.Callback nav = new GnssNavigationMessage.Callback() {
        @Override public void onGnssNavigationMessageReceived(GnssNavigationMessage m) {
            if (!active || m.getType() != GnssNavigationMessage.TYPE_GPS_L1CA) return;
            int sv = m.getSvid(), status = m.getStatus();
            if (sv < 1 || sv > 32 || (status != 1 && status != 2)) return;
            heard |= 1 << (sv-1);
            byte[][] frames = request.navigation(sv, m.getSubmessageId(), status, m.getData());
            if (frames != null) add(-1, frames);
        }
    };
    private final GnssMeasurementsEvent.Callback raw = new GnssMeasurementsEvent.Callback() {
        @Override public void onGnssMeasurementsReceived(GnssMeasurementsEvent e) {
            GnssClock clock = e.getClock();
            if (!active || clock.getTimeNanos() == lastTime) return;
            lastTime = clock.getTimeNanos();
            long now = SystemClock.elapsedRealtime();
            long at = clock.hasElapsedRealtimeNanos() ? clock.getElapsedRealtimeNanos()/1000000 : now;
            if (at > now || now-at > 5000) at = now; // Some HALs repeat the first elapsed time.
            AssistPacket.Codes codes = new AssistPacket.Codes();
            int locks = 0;
            for (GnssMeasurement m : e.getMeasurements()) {
                int sv = m.getSvid(), state = m.getState();
                if (m.getConstellationType() != GnssStatus.CONSTELLATION_GPS || sv < 1 || sv > 32
                        || !m.hasCarrierFrequencyHz() || Math.abs(m.getCarrierFrequencyHz()-1575420000) > 1000000
                        || !m.hasCodeType() || !"C".equals(m.getCodeType())
                        || (state & GnssMeasurement.STATE_CODE_LOCK) == 0) continue;
                locks |= 1 << (sv-1);
                boolean tow = (state & (GnssMeasurement.STATE_TOW_DECODED | GnssMeasurement.STATE_TOW_KNOWN)) != 0;
                boolean ambiguous = (state & GnssMeasurement.STATE_MSEC_AMBIGUOUS) != 0;
                codes.add(request.code(sv, m.getReceivedSvTimeNanos(), m.getTimeOffsetNanos(),
                        m.getReceivedSvTimeUncertaintyNanos(), m.getCn0DbHz(),
                        m.getPseudorangeRateMetersPerSecond(), m.getPseudorangeRateUncertaintyMetersPerSecond(),
                        tow, ambiguous));
            }
            // Phase alone still leaves room for acquisition of an absolute pair.
            progress.observe(at, Integer.bitCount(locks), codes.timed());
            long utc = System.currentTimeMillis() - (now-at);
            boolean queued = codes.mask != 0 && outbox.add(at, codes.frames(request, utc));
            // This callback belongs to the actual Assist request. Continuous
            // reference tracking can receive many additional raw epochs.
            if (Recorder.live != null)
                Recorder.link(Events.at("assistCodes").v("id", Integer.toUnsignedLong(request.id))
                        .v("utcMs", utc).v("sampleMs", at).v("timeNs", clock.getTimeNanos())
                        .v("locks", Integer.toUnsignedLong(locks)).v("sv", Integer.toUnsignedLong(codes.mask))
                        .v("phase", Integer.toUnsignedLong(codes.phase)).v("coarse", Integer.toUnsignedLong(codes.coarse))
                        .v("queued", queued));
            if (queued) pump.run();
        }
    };
    private final GnssStatus.Callback sky = new GnssStatus.Callback() {
        @Override public void onSatelliteStatusChanged(GnssStatus s) {
            long now = SystemClock.elapsedRealtime();
            if (!active || now-lastSky < 5000) return;
            lastSky = now;
            int[] ids = new int[128], rays = new int[128];
            int n = 0;
            for (int i = 0; i < s.getSatelliteCount(); ++i) {
                int type = s.getConstellationType(i), key = type*1024+s.getSvid(i);
                int j = 0;
                while (j < n && ids[j] != key) ++j;
                if (j == ids.length) continue;
                int cn = Math.max(0, Math.min(127, Math.round(s.getCn0DbHz(i))));
                // A dual-frequency satellite casts one shadow.
                if (j < n && cn <= ((rays[j]>>>16)&127)) continue;
                if (j == n) ids[n++] = key;
                int az = Math.round(s.getAzimuthDegrees(i)/2) % 180;
                int el = Math.max(0, Math.min(90, Math.round(s.getElevationDegrees(i))));
                if (type == GnssStatus.CONSTELLATION_GLONASS) cn |= 128;
                rays[j] = az | (el << 8) | (cn << 16);
            }
            add(now, request.sky(rays, n));
        }
    };
    void start(Executor executor) {
        active = true;
        try { gps.registerGnssNavigationMessageCallback(executor, nav); } catch (RuntimeException ignored) {}
        try { gps.registerGnssStatusCallback(executor, sky); } catch (RuntimeException ignored) {}
        try {
            gps.registerGnssMeasurementsCallback(new GnssMeasurementRequest.Builder()
                    .setFullTracking(false).setIntervalMillis(1000).build(), executor, raw);
        } catch (RuntimeException ignored) {}
    }
    void close() {
        if (!active) return;
        active = false;
        try { gps.unregisterGnssMeasurementsCallback(raw); } catch (RuntimeException ignored) {}
        try { gps.unregisterGnssNavigationMessageCallback(nav); } catch (RuntimeException ignored) {}
        try { gps.unregisterGnssStatusCallback(sky); } catch (RuntimeException ignored) {}
    }
}
