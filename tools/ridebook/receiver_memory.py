#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure serial dependence of distinct receiver measurements. Emit aggregates only."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
import json
from math import cos, sin, radians, hypot, isfinite
from pathlib import Path
from statistics import median, fmean

from decode_flight import slots
from phone_gnss import badge_sessions, badge_time_ms, checkpoints, nearest, project
from phone_lnav import code_epoch, ecef, observations_at, orbit_at, orbits
from corridor import LAT0
from range_factor import geometric
from utc_windows import instant

LAGS = (1, 3, 6, 12, 30, 60, 120, 300, 600)


class Memory:
    """Pool signed lag pairs within a leg, receiver and channel. One vote per epoch."""
    def __init__(self):
        self.data = defaultdict(dict)

    def add(self, series, t, value, weight=1.):
        if all(map(isfinite, value)) and weight > 0:
            self.data[series].setdefault(t, (*value, weight))

    def visibility(self, leg, t, visible):
        # A complete callback gives a set of reported identities, including
        # the empty set. A missing callback supplies no measurement.
        self.data[leg, None].setdefault(t, frozenset(visible))

    def report(self, tolerance=260, max_gap=6500):
        sums = defaultdict(Counter)
        blocks = defaultdict(set)
        times = set()
        for (leg, channel), values in self.data.items():
            clock = sorted(values)
            times.update((leg, t) for t in clock)
            # Centre each channel within its leg. Use a sparse dot product
            # for the vector of reported satellite identities.
            masks = isinstance(values[clock[0]], frozenset)
            if masks:
                freq = Counter(key for keys in values.values() for key in keys)
                norm2 = sum(v*v for v in freq.values())/len(clock)**2
                offset = {t: sum(freq[key] for key in keys)/len(clock) for t, keys in values.items()}
            else:
                centre = [fmean(axis) for axis in list(zip(*values.values()))[:-1]]
            start = 0
            for i, t in enumerate(clock):
                if i and t-clock[i-1] > max_gap:
                    start = i
                a = values[t]
                for dt in LAGS:
                    u = t-1000*dt
                    if u+tolerance < clock[start]:
                        break
                    j = bisect_left(clock, u, start, i)
                    if j == i or (j > start and u-clock[j-1] <= clock[j]-u):
                        j -= 1
                    if j < start or j == i or abs(clock[j]-u) > tolerance:
                        continue
                    b = values[clock[j]]
                    s = sums[dt]
                    if masks:
                        w = 1.
                        correction = norm2-offset[t]-offset[clock[j]]
                        s['cross'] += len(a & b)+correction
                        s['scale'] += .5*(len(a)+len(b))+correction
                    else:
                        w = min(a[-1], b[-1])
                        for x, y, m in zip(a, b, centre):
                            s['cross'] += w*(x-m)*(y-m)
                            s['scale'] += .5*w*((x-m)**2+(y-m)**2)
                    s['matched'] += w
                    blocks[dt].add((leg, t//600000))
        return dict(epochs=len(times), channels=len(self.data), lags={dt: dict(
            paired_weight=round(s['matched'], 2), blocks_10min=len(blocks[dt]),
            rho=round(s['cross']/s['scale'], 4) if s['scale'] > 0 else None) for dt, s in sorted(sums.items())})


def residual(x, y, sigma):
    # Bounded signed residual. Keep the direction of a large discrepancy.
    scale = hypot(max(1., sigma), x, y)
    return x/scale, y/scale


def position(fix):
    return project(fix['lon'], fix['lat'])


def velocity(fix):
    if 'speedMps' in fix and 'bearingDeg' in fix:
        a = radians(fix['bearingDeg'])
        return fix['speedMps']*sin(a), fix['speedMps']*cos(a)
    return 0., 0.


def ground_scale(fix):
    return cos(radians(fix['lat']))/cos(radians(LAT0))


def ecef_velocity(fix):
    east, north = velocity(fix)
    a, b = radians(fix['lon']), radians(fix['lat'])
    return (-sin(a)*east - sin(b)*cos(a)*north,
            cos(a)*east - sin(b)*sin(a)*north, cos(b)*north)


def differences(values, scale):
    # A common clock or drift cancels. Preserve the subtraction order
    # across epochs, including when a different satellite is strongest.
    keys = sorted(values)
    for i, first in enumerate(keys):
        for second in keys[:i]:
            delta = values[first]-values[second]
            yield (first, second), delta/hypot(scale, delta)


def pair_residuals(obs, xyz):
    return differences({sv: code-geometric(xyz, point, 'transmit-ecef')
                        for _, sv, code, point in obs}, 30.)


def rate_errors(signals, week, nav, obs, xyz, speed):
    """Match RangeObservation::resolve and RangePanel::cost on the badge."""
    points = {sv: point for _, sv, _, point in obs}
    for m in signals:
        sv = m['sv']
        if sv not in points or not (m.get('rateSigmaMps', 0) > 0 and isfinite(m['rateMps'])):
            continue
        tow = m['txNs'] / 1e9
        eph = orbit_at(sv, week, tow, nav)
        ahead, plus = eph.transmit(tow + .5)
        back, minus = eph.transmit(tow - .5)
        distance = geometric(xyz, points[sv], 'transmit-ecef')
        expected = sum((p-q)*(a-b-v) for p, q, a, b, v in zip(points[sv], xyz, ahead, back, speed))/distance
        yield sv, m['rateMps'] + plus - minus - expected


def analyse(phone, rides, windows, stationary=False):
    if not windows or any(a >= b for a, b in windows) or any(b > c for (_, b), (c, _) in zip(windows, windows[1:])):
        raise ValueError('Supply ordered disjoint UTC windows')

    def leg(t):
        return next((i for i, (start, stop) in enumerate(windows) if start <= t < stop), None)

    sources = defaultdict(Memory)
    counts = Counter()
    fixes, providers = {}, {}
    badges, centre = defaultdict(dict), {}
    if rides:
        boot = None
        segment = 0
        for r in slots(badge_sessions(rides)):
            if not r or r.kind in (3, 5, 12, 13):
                segment += 1
                continue
            if r.boot != boot:
                boot = r.boot
                segment += 1
            if not r.utc:
                continue
            t = badge_time_ms(r)
            k = leg(t)
            if k is None:
                continue
            if r.kind == 2 and r.systems and 0 <= r.signals <= r.listed < 255:
                sources['badge_count'].add((k, segment), t, (r.signals,))
            if r.kind == 1 and not r.flags & 64 and r.receiver_tod_ms < 86400000 and min(r.x_m, r.y_m) > -(1 << 31):
                badges[k, segment][t] = r
    if phone:
        with phone.open('rb') as stream:
            for row in checkpoints(stream):
                if not row:
                    continue
                if row['type'] == 'networkLocation' and 'elapsedNs' in row and 'lat' in row:
                    counts['network_callbacks'] += 1
                    providers.setdefault(row['elapsedNs'], row)
                if row['type'] == 'fix' and not row['mock'] and leg(row['utcMs']) is not None:
                    fixes[row['utcMs']] = row
                if row['type'] == 'sky':
                    t = row['wallMs']
                    k = leg(t)
                    if k is None:
                        continue
                    sky = {}
                    for s in row['satellites']:
                        key = s.get('system', 0), s.get('sv', 0)
                        if min(key) > 0:
                            sky[key] = max(sky.get(key, 0), s.get('cn0', 0))
                    sources['phone_count'].add((k, None), t, (sum(v > 0 for v in sky.values()),))
                    sources['phone_visibility'].visibility(k, t, (key for key, cn in sky.items() if cn > 0))
    times = sorted(fixes)
    counts.update(phone_fixes=len(fixes), network_distinct=len(providers))
    if stationary:
        for k in range(len(windows)):
            points = [ecef(f['lon'], f['lat'], f['ellipsoidM']) for t, f in fixes.items()
                      if leg(t) == k and 'ellipsoidM' in f]
            if points:
                centre[k] = tuple(map(median, zip(*points)))
    for (k, segment), by_time in badges.items():
        if stationary:
            x, y = median(r.x_m for r in by_time.values()), median(r.y_m for r in by_time.values())
        for t, r in by_time.items():
            if stationary:
                sources['badge_stationary'].add((k, segment), t, residual(r.x_m-x, r.y_m-y, r.sigma_m))
                if r.measured_dmps >= 0:
                    sources['badge_stationary_speed'].add((k, segment), t, (.1*r.measured_dmps,))
            u = nearest(times, t)
            # This is the timestamp resolution of the reference series. Other
            # observations remain in their own series and in the original log.
            if u is None or leg(u) != k or abs(u-t) > 500:
                continue
            f = fixes[u]
            px, py = position(f)
            vx, vy = velocity(f)
            dx, dy = (r.x_m-px)*ground_scale(f)-vx*(t-u)*.001, r.y_m-py-vy*(t-u)*.001
            sigma = hypot(r.sigma_m, f.get('accuracyM', 0)/1.5096)
            sources['position_difference'].add((k, segment), t, residual(dx, dy, sigma))
            if r.measured_dmps >= 0 and 'speedMps' in f:
                dv = .1*r.measured_dmps-f['speedMps']
                sources['speed_difference'].add((k, segment), t, (dv/hypot(1., dv),))
                if 0 <= r.course_deg < 360 and 'bearingDeg' in f:
                    a = radians(r.course_deg)
                    sources['velocity_difference'].add((k, segment), t,
                        residual(.1*r.measured_dmps*sin(a)-vx, .1*r.measured_dmps*cos(a)-vy, 1))
    for r in providers.values():
        t = r['utcMs']
        k, u = leg(t), nearest(times, t)
        if k is None:
            continue
        x, y = position(r)
        sigma = r.get('accuracyM', 0)/1.5096
        if u is not None and leg(u) == k and abs(t-u) <= 500:
            px, py = position(fixes[u])
            sources['network_phone'].add((k, None), t, residual((x-px)*ground_scale(r), y-py, sigma))
        for (window, segment), by_time in badges.items():
            if window == k:
                v = nearest(sorted(by_time), t)
                if v is not None and abs(v-t) <= 500:
                    b = by_time[v]
                    sources['network_badge'].add((k, segment), t, residual((x-b.x_m)*ground_scale(r), y-b.y_m, sigma))
    if phone:
        # For diagnostics only: use every valid ephemeris in the recording.
        # Compare with the co-timed phone solution or one fixed site per leg.
        nav = orbits(phone)
        seen = set()
        with phone.open('rb') as stream:
            for row in checkpoints(stream):
                if not row or row['type'] != 'raw':
                    continue
                t, week, signals = code_epoch(row)
                if week is None or t is None or t in seen or len(signals) < 2:
                    continue
                k = leg(t)
                if k is None:
                    continue
                seen.add(t)
                counts['raw_pairs'] += 1
                obs = observations_at(signals, week, nav)
                if len(obs) < 2:
                    continue
                counts['orbit_pairs'] += 1
                speed = None
                if stationary and k in centre:
                    xyz, speed = centre[k], (0., 0., 0.)
                else:
                    u = nearest(times, t)
                    if u is None or abs(t-u) > 500 or leg(u) != k or 'ellipsoidM' not in fixes[u]:
                        continue
                    f = fixes[u]
                    xyz = ecef(f['lon'], f['lat'], f['ellipsoidM'])
                    if 'speedMps' in f and 'bearingDeg' in f:
                        speed = ecef_velocity(f)
                counts['referenced_pairs'] += 1
                serial = row['clock']['discontinuities']
                for pair, error in pair_residuals(obs, xyz):
                    sources['code_difference'].add((k, (serial, pair)), t, (error,), 2/(len(obs)*(len(obs)-1)))
                if speed is not None:
                    rates = dict(rate_errors(signals, week, nav, obs, xyz, speed))
                    for pair, error in differences(rates, 2.):
                        sources['rate_difference'].add((k, (serial, pair)), t, (error,), 2/(len(rates)*(len(rates)-1)))
    return dict(counts=dict(counts), series={s: v.report(max_gap=16500 if s == 'badge_count' else 6500)
                                            for s, v in sources.items()})


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--phone', type=Path)
    p.add_argument('--badge', type=Path, nargs='+', default=[])
    p.add_argument('--window', nargs=2, type=instant, required=True, action='append')
    p.add_argument('--stationary', action='store_true')
    a = p.parse_args()
    if not (a.phone or a.badge):
        p.error('supply at least one recording')
    print(json.dumps(analyse(a.phone, a.badge, a.window, a.stationary), indent=2, allow_nan=False))
