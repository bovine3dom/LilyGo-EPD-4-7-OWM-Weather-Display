# SPDX-License-Identifier: GPL-3.0-only
"""Measure optional Assist observations. Keep both sources out of GPS reference fixes."""
from bisect import bisect_left
from collections import Counter, defaultdict
from math import degrees, dist, hypot, isfinite, sqrt
from statistics import fmean

from phone_sensor_check import cross_check
from utc_windows import excluded


def motion_summary(samples):
    """Integrate on the sensor clock. A hand turn also contributes to this angle."""
    out = {name: len(samples[name]) for name in ('gyro', 'gravity', 'accel')}
    gravity = samples['gravity']
    times = sorted(gravity)
    if len(times) < 2:
        return out
    out['gravity_max_gap_s'] = round(max(b-a for a, b in zip(times, times[1:])) / 1e9, 4)

    def aligned(kind):
        for t, vector in sorted(samples[kind].items()):
            if times[0] <= t <= times[-1]:
                j = max(1, bisect_left(times, t))
                a, b = times[j-1:j+1]
                f = (t-a)/(b-a)
                g = tuple(x + f*(y-x) for x, y in zip(gravity[a], gravity[b]))
                if hypot(*g) > 0:
                    yield t, vector, g

    acc = [dist(a, g)**2 for _, a, g in aligned('accel')]
    if acc:
        out['acceleration_rms_mps2'] = round(sqrt(fmean(acc)), 4)
    yaw = transverse = max_dt = 0
    prev = first = None
    for t, omega, g in aligned('gyro'):
        up = sum(x*y for x, y in zip(omega, g))/hypot(*g)
        tilt = sqrt(max(0, sum(x*x for x in omega) - up*up))
        if prev is None:
            first = t
        else:
            dt = (t-prev[0])/1e9
            max_dt = max(max_dt, dt)
            yaw += (prev[1]+up)*dt/2
            transverse += (prev[2]+tilt)*dt/2
        prev = t, up, tilt
    if max_dt:
        # Android uses right-handed angular velocity. A positive compass turn is clockwise.
        out.update(start_ns=first, end_ns=prev[0],
                   span_s=round((prev[0]-first)/1e9, 4), gyro_max_gap_s=round(max_dt, 4),
                   right_deg=round(-degrees(yaw), 3), transverse_deg=round(degrees(transverse), 3))
    return out


class SensorLog:
    def __init__(self, windows):
        self.windows = windows
        self.network = {}
        self.observations = {}
        self.results = Counter()
        self.replies = {}
        self.motion = []
        self.current = None
        self.samples = defaultdict(dict)

    def finish(self, complete):
        if self.current is not None:
            self.motion.append(dict(id=self.current, complete=complete, **motion_summary(self.samples)))
            self.current = None
            self.samples.clear()

    def observe(self, row):
        kind = row['type']
        if kind == 'assistReply' and row['kind'] == 2:
            self.replies[row['id']] = 'fixNs' in row
        elif kind == 'networkLocation':
            path = row['path']
            self.results[path + '_' + row['result']] += 1
            if row['result'] != 'fix':
                return
            if row.get('mock') or row.get('provider') != 'network':
                self.results['mock_or_other_provider'] += 1
                return
            if excluded(self.windows, row.get('utcMs')):
                self.results['omitted'] += 1
                return
            t = row['elapsedNs']
            if t in self.network:
                self.results['repeat_deliveries'] += 1
            else:
                self.observations[t] = row
                self.network[t] = dict(id=row['id'], path=path, age_s=round((row['bootNs']-t)/1e9, 3),
                                       radius_m=row.get('accuracyM'))
        elif kind == 'motionStart':
            self.finish(False)
            self.current = row['id']
        elif kind == 'motionEnd' and self.current == row['id']:
            self.finish(True)
        elif kind == 'motion' and self.current == row['id']:
            t = row['elapsedNs']
            wall = row['wallMs'] + (t-row['bootNs'])/1e6
            # Break the integral at each excluded interval, even across a sampling gap.
            if excluded(self.windows, wall):
                return
            if self.samples and any(self.last_wall < end and start <= wall for start, end in self.windows):
                self.finish(False)
                self.current = row['id']
            v = tuple(row.get(k) for k in ('x', 'y', 'z'))
            if all(x is not None and isfinite(x) for x in v):
                self.samples[row['sensor']][t] = v
                self.last_wall = wall

    def summary(self, gps=()):
        self.finish(False)
        if not (self.results or self.motion):
            return None
        missing = {p['id'] for p in self.network.values() if self.replies.get(p['id']) is False}
        return dict(network_results=dict(self.results), distinct_network_positions=len(self.network),
                    new_network_with_no_gps_reply_fix=len(missing), positions=list(self.network.values()),
                    motion=self.motion, **cross_check(gps, self.observations, self.motion, self.windows))
