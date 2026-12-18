# SPDX-License-Identifier: GPL-3.0-only
"""Cross-check optional sensors on the phone clock. Return diagnostics without coordinates."""
from bisect import bisect_left
from collections import Counter, defaultdict
from math import cos, erf, exp, fsum, hypot, isfinite, pi, radians, sqrt
from statistics import fmean

R68 = 1.5096
LEVELS = (50, 80, 90, 95)
SCALES = (.5, 1., 2., 4.)
ANGLES = tuple(cos((i+.5)*pi/128) for i in range(64))


def gaussian_score(distance, sigma):
    """Energy score and radial rank for a 2D isotropic predictive observation.

    Average absolute 1D projections over direction to integrate the expected
    Euclidean distance. Half the expected pair separation is sigma*sqrt(pi)/2.
    """
    def projection(c):
        x = distance*c
        z = x/(sqrt(2)*sigma)
        return x*erf(z) + sigma*sqrt(2/pi)*exp(-z*z)
    first = pi/2*fsum(map(projection, ANGLES))/len(ANGLES)
    return first - sigma*sqrt(pi)/2, 1-exp(-.5*(distance/sigma)**2)


def wrap(angle):
    return (angle+180) % 360-180


class Reference:
    def __init__(self, gps, windows):
        self.gps = {f['elapsedNs']: f for f in gps if 'elapsedNs' in f and not f.get('mock')}
        self.times = sorted(self.gps)
        self.windows = windows

    def bracket(self, t):
        i = bisect_left(self.times, t)
        if i == len(self.times):
            return None
        b = self.times[i]
        if b == t:
            return i, i, 0.
        if not i:
            return None
        a = self.times[i-1]
        return i-1, i, (t-a)/(b-a)

    def available(self, i, j):
        rows = [self.gps[k] for k in self.times[i:j+1]]
        if any(f.get('shared') for f in rows):
            return 'shared_gps'
        a, b = rows[0]['utcMs'], rows[-1]['utcMs']
        if any(min(a, b) < hi and lo <= max(a, b) for lo, hi in self.windows):
            return 'excluded_interval'
        return None

    def course(self, burst):
        start = self.bracket(burst['start_ns'])
        end = self.bracket(burst['end_ns'])
        if not start or not end:
            return 'no_bracket'
        i, j = start[0], end[1]
        reason = self.available(i, j)
        if reason:
            return reason
        times = self.times[i:j+1]
        headings = [self.gps[t].get('bearingDeg') for t in times]
        if any(h is None or not isfinite(h) for h in headings):
            return 'missing_course'
        # Unwrap each adjacent pair before integrating, including the two
        # fractions at the edges of the IMU window. Keep hand turns > 360°.
        angle = 0.
        for k, (a, b) in enumerate(zip(times, times[1:])):
            weight = (min(b, burst['end_ns'])-max(a, burst['start_ns']))/(b-a)
            angle += weight*wrap(headings[k+1]-headings[k])
        burst.update(gps_turn_deg=round(angle, 3), turn_difference_deg=round(burst['right_deg']-angle, 3),
                     gps_max_gap_s=round(max(b-a for a, b in zip(times, times[1:]))/1e9, 3))
        return 'paired'

    def network(self, row, acceleration_sigma=1.):
        t = row['elapsedNs']
        pair = self.bracket(t)
        if not pair:
            return 'no_bracket', None
        i, j, f = pair
        why = self.available(i, j)
        if why:
            return why, None
        a, b = self.gps[self.times[i]], self.gps[self.times[j]]
        for p in (a, b, row):
            if any(p.get(k) is None or not isfinite(p[k]) for k in ('lat', 'lon', 'accuracyM')) or p['accuracyM'] <= 0:
                return 'incomplete', None
        # Local tangent displacement. Adjacent GPS errors may be fully
        # correlated. Include the interpolation error from unknown acceleration.
        x = wrap(a['lon']-row['lon'] + f*wrap(b['lon']-a['lon'])) * cos(radians(row['lat']))
        y = a['lat']-row['lat'] + f*(b['lat']-a['lat'])
        d = 6371000*radians(hypot(x, y))
        span = (self.times[j]-self.times[i])/1e9
        ref_sigma = hypot(((1-f)*a['accuracyM']+f*b['accuracyM'])/R68,
                          .5*acceleration_sigma*f*(1-f)*span*span)
        band = 'exact' if not span else 'up_to_2s' if span <= 2 else '2_to_10s' if span <= 10 else 'long_gap'
        return band, (d, row['accuracyM']/R68, ref_sigma)


def cross_check(gps, network, motion, windows):
    ref = Reference(gps, windows)
    groups = defaultdict(list)
    counts = Counter()
    for row in network.values():
        key, pair = ref.network(row)
        counts[key] += 1
        if pair:
            groups[key].append(pair)
    for burst in motion:
        if 'start_ns' in burst:
            burst['gps_reference'] = ref.course(burst)
            for segment in burst.get('segments', ()):
                segment['gps_reference'] = ref.course(segment)
    scores = {}
    for band, pairs in groups.items():
        scores[band] = {}
        for scale in SCALES:
            rows = [gaussian_score(d, hypot(scale*reported, receiver)) for d, reported, receiver in pairs]
            coverage = {str(level): round(100*fmean(rank <= level/100 for _, rank in rows), 2) for level in LEVELS}
            scores[band][f'{scale:g}x'] = dict(mean_energy_m=round(fmean(v for v, _ in rows), 2),
                                              coverage_pct=coverage)
    return dict(network_reference=dict(counts), network_radius_sensitivity=scores)
