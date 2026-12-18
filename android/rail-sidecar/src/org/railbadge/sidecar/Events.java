// SPDX-License-Identifier: GPL-3.0-only
package org.railbadge.sidecar;

import android.location.*;
import android.os.Build;
import android.os.SystemClock;
import android.util.Base64;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Write raw fields verbatim. Missing optional fields stay absent, including clock biases. */
final class Events {
    static final class Row extends JSONObject {
        Row v(String key, Object value) {
            if (value == null || (value instanceof Double && !Double.isFinite((Double)value))
                    || (value instanceof Float && !Float.isFinite((Float)value))) return this;
            try { put(key, value); }
            catch (JSONException e) { throw new IllegalArgumentException(e); }
            return this;
        }
    }

    static Row at(String type) {
        long bootNs = SystemClock.elapsedRealtimeNanos();
        return new Row().v("type", type).v("bootNs", bootNs).v("wallMs", System.currentTimeMillis());
    }

    static Row start(LocationManager manager) {
        GnssCapabilities c = manager.getGnssCapabilities();
        return at("start").v("schema", 1).v("model", Build.MODEL).v("sdk", Build.VERSION.SDK_INT)
                .v("receiver", manager.getGnssHardwareModelName()).v("year", manager.getGnssYearOfHardware())
                .v("rawCapable", c.hasMeasurements()).v("navCapable", c.hasNavigationMessages())
                .v("adrCapability", c.hasAccumulatedDeltaRange()).v("intervalMs", 1000);
    }

    // A short GPS test has permission to save only timing and quality for old fixes.
    static Row fixMeta(String type, Location f) {
        Row r = at(type).v("utcMs", f.getTime()).v("elapsedNs", f.getElapsedRealtimeNanos())
                .v("mock", f.isMock());
        if (f.hasElapsedRealtimeUncertaintyNanos()) r.v("elapsedSigmaNs", f.getElapsedRealtimeUncertaintyNanos());
        if (f.hasAccuracy()) r.v("accuracyM", f.getAccuracy());
        return r;
    }

    static Row fix(Location f) { return position("fix", f); }

    static Row position(String type, Location f) {
        Row r = fixMeta(type, f).v("lat", f.getLatitude()).v("lon", f.getLongitude());
        if (f.hasAltitude()) r.v("ellipsoidM", f.getAltitude());
        if (f.hasVerticalAccuracy()) r.v("verticalSigmaM", f.getVerticalAccuracyMeters());
        if (f.hasMslAltitude()) r.v("mslM", f.getMslAltitudeMeters());
        if (f.hasMslAltitudeAccuracy()) r.v("mslSigmaM", f.getMslAltitudeAccuracyMeters());
        if (f.hasSpeed()) r.v("speedMps", f.getSpeed());
        if (f.hasSpeedAccuracy()) r.v("speedSigmaMps", f.getSpeedAccuracyMetersPerSecond());
        if (f.hasBearing()) r.v("bearingDeg", f.getBearing());
        if (f.hasBearingAccuracy()) r.v("bearingSigmaDeg", f.getBearingAccuracyDegrees());
        return r;
    }

    static Row sky(GnssStatus s) {
        Row out = at("sky");
        JSONArray satellites = new JSONArray();
        for (int i = 0; i < s.getSatelliteCount(); i++) {
            Row r = new Row().v("system", s.getConstellationType(i)).v("sv", s.getSvid(i))
                    .v("azDeg", s.getAzimuthDegrees(i)).v("elDeg", s.getElevationDegrees(i))
                    .v("cn0", s.getCn0DbHz(i)).v("used", s.usedInFix(i))
                    .v("ephemeris", s.hasEphemerisData(i)).v("almanac", s.hasAlmanacData(i));
            if (s.hasCarrierFrequencyHz(i)) r.v("hz", s.getCarrierFrequencyHz(i));
            if (s.hasBasebandCn0DbHz(i)) r.v("basebandCn0", s.getBasebandCn0DbHz(i));
            satellites.put(r);
        }
        return out.v("satellites", satellites);
    }

    static Row nav(GnssNavigationMessage m) {
        return at("nav").v("messageType", m.getType()).v("sv", m.getSvid()).v("status", m.getStatus())
                .v("id", m.getMessageId()).v("subId", m.getSubmessageId())
                .v("data", Base64.encodeToString(m.getData(), Base64.NO_WRAP));
    }

    private static Row clock(GnssClock c) {
        Row r = new Row().v("timeNs", c.getTimeNanos()).v("discontinuities", c.getHardwareClockDiscontinuityCount());
        if (c.hasFullBiasNanos()) r.v("fullBiasNs", c.getFullBiasNanos());
        if (c.hasBiasNanos()) r.v("biasNs", c.getBiasNanos());
        if (c.hasBiasUncertaintyNanos()) r.v("biasSigmaNs", c.getBiasUncertaintyNanos());
        if (c.hasDriftNanosPerSecond()) r.v("driftNsps", c.getDriftNanosPerSecond());
        if (c.hasDriftUncertaintyNanosPerSecond()) r.v("driftSigmaNsps", c.getDriftUncertaintyNanosPerSecond());
        if (c.hasTimeUncertaintyNanos()) r.v("timeSigmaNs", c.getTimeUncertaintyNanos());
        if (c.hasLeapSecond()) r.v("leapS", c.getLeapSecond());
        if (c.hasElapsedRealtimeNanos()) r.v("elapsedNs", c.getElapsedRealtimeNanos());
        if (c.hasElapsedRealtimeUncertaintyNanos()) r.v("elapsedSigmaNs", c.getElapsedRealtimeUncertaintyNanos());
        if (c.hasReferenceConstellationTypeForIsb()) r.v("refSystem", c.getReferenceConstellationTypeForIsb());
        if (c.hasReferenceCarrierFrequencyHzForIsb()) r.v("refHz", c.getReferenceCarrierFrequencyHzForIsb());
        if (c.hasReferenceCodeTypeForIsb()) r.v("refCode", c.getReferenceCodeTypeForIsb());
        return r;
    }

    @SuppressWarnings("deprecation") // Retain legacy fields if the chipset supplies them.
    private static Row signal(GnssMeasurement m) {
        Row r = new Row().v("system", m.getConstellationType()).v("sv", m.getSvid()).v("state", m.getState())
                .v("offsetNs", m.getTimeOffsetNanos()).v("txNs", m.getReceivedSvTimeNanos())
                .v("txSigmaNs", m.getReceivedSvTimeUncertaintyNanos()).v("cn0", m.getCn0DbHz())
                .v("rateMps", m.getPseudorangeRateMetersPerSecond())
                .v("rateSigmaMps", m.getPseudorangeRateUncertaintyMetersPerSecond())
                .v("adrState", m.getAccumulatedDeltaRangeState()).v("adrM", m.getAccumulatedDeltaRangeMeters())
                .v("adrSigmaM", m.getAccumulatedDeltaRangeUncertaintyMeters()).v("multipath", m.getMultipathIndicator());
        if (m.hasCarrierFrequencyHz()) r.v("hz", m.getCarrierFrequencyHz());
        if (m.hasCodeType()) r.v("code", m.getCodeType());
        if (m.hasBasebandCn0DbHz()) r.v("basebandCn0", m.getBasebandCn0DbHz());
        if (m.hasSnrInDb()) r.v("snrDb", m.getSnrInDb());
        if (m.hasCarrierCycles()) r.v("cycles", m.getCarrierCycles());
        if (m.hasCarrierPhase()) r.v("phase", m.getCarrierPhase());
        if (m.hasCarrierPhaseUncertainty()) r.v("phaseSigma", m.getCarrierPhaseUncertainty());
        if (m.hasAutomaticGainControlLevelDb()) r.v("agcDb", m.getAutomaticGainControlLevelDb());
        if (m.hasFullInterSignalBiasNanos()) r.v("isbNs", m.getFullInterSignalBiasNanos());
        if (m.hasFullInterSignalBiasUncertaintyNanos()) r.v("isbSigmaNs", m.getFullInterSignalBiasUncertaintyNanos());
        if (m.hasSatelliteInterSignalBiasNanos()) r.v("svIsbNs", m.getSatelliteInterSignalBiasNanos());
        if (m.hasSatelliteInterSignalBiasUncertaintyNanos()) r.v("svIsbSigmaNs", m.getSatelliteInterSignalBiasUncertaintyNanos());
        return r;
    }

    static Row raw(GnssMeasurementsEvent event) {
        Row out = at("raw").v("clock", clock(event.getClock()));
        if (event.hasIsFullTracking()) out.v("full", event.isFullTracking());
        JSONArray signals = new JSONArray(), agc = new JSONArray();
        for (GnssMeasurement measurement : event.getMeasurements()) signals.put(signal(measurement));
        for (GnssAutomaticGainControl a : event.getGnssAutomaticGainControls()) {
            agc.put(new Row().v("system", a.getConstellationType()).v("hz", a.getCarrierFrequencyHz())
                    .v("levelDb", a.getLevelDb()));
        }
        return out.v("signals", signals).v("agc", agc);
    }
}
