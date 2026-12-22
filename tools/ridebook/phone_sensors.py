# SPDX-License-Identifier: GPL-3.0-only
"""Measure optional Assist observations. Keep both sources out of GPS reference fixes."""
from bisect import bisect_left
from collections import Counter, defaultdict
from math import degrees, dist, hypot, isfinite, sqrt
from statistics import fmean

from phone_sensor_check import cross_check
from utc_windows import excluded


WINDOW_NS = 3_000_000_000


def motion_summary(samples, received, rolling=None):
    """Integrate on the sensor clock. Keep callback times for causal replay."""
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
                    ready = max(received[kind, t], received['gravity', a], received['gravity', b])
                    yield t, vector, g, ready, (b-a)/1e9

    acc = []
    for t, a, g, ready, gap in aligned('accel'):
        # Resolve the component in the horizontal plane. Retain the vector
        # until after averaging, so vibration contributes little to thrust.
        scale = sum(x*y for x, y in zip(a, g))/sum(y*y for y in g)
        horizontal = tuple(x-scale*y for x, y in zip(a, g))
        acc.append((t, dist(a, g)**2, ready, a, horizontal, gap))
    if acc:
        out['acceleration_rms_mps2'] = round(sqrt(fmean(v[1] for v in acc)), 4)
    # Reporting windows only. A hand movement at the start of a search
    # should remain distinguishable from a steady middle or an opposite turn.
    width = WINDOW_NS
    windows = []
    yaw = transverse = max_dt = 0
    prev = first = None
    for t, omega, g, ready, gap in aligned('gyro'):
        up = sum(x*y for x, y in zip(omega, g))/hypot(*g)
        tilt = sqrt(max(0, sum(x*x for x in omega) - up*up))
        if prev is None:
            first = t
        else:
            dt = (t-prev[0])/1e9
            max_dt = max(max_dt, dt)
            yaw += (prev[1]+up)*dt/2
            transverse += (prev[2]+tilt)*dt/2
            # Split the same integral at exact boundaries, even when the
            # sensor clocks interleave. Retain the gap across each split.
            begin = prev[0]
            while begin < t:
                index = (begin-first)//width
                end = min(t, first+(index+1)*width)
                if index == len(windows):
                    windows.append(dict(start_ns=begin, right_deg=0., transverse_deg=0., gyro_max_gap_s=0.,
                                        gravity_max_gap_s=0., ready_ns=0))
                part = windows[index]
                part['end_ns'] = end
                part['ready_ns'] = max(part['ready_ns'], prev[3], ready)
                part['gravity_max_gap_s'] = max(part['gravity_max_gap_s'], prev[4], gap)
                f = ((begin-prev[0])+(end-prev[0]))/(2*(t-prev[0]))
                seconds = (end-begin)/1e9
                part['right_deg'] -= degrees((prev[1]+f*(up-prev[1]))*seconds)
                part['transverse_deg'] += degrees((prev[2]+f*(tilt-prev[2]))*seconds)
                part['gyro_max_gap_s'] = max(dt, part['gyro_max_gap_s'])
                begin = end
        prev = t, up, tilt, ready, gap
    if max_dt:
        energy = defaultdict(list)
        for sample in acc:
            t, _, ready = sample[:3]
            if first <= t <= prev[0]:
                i = min(len(windows)-1, (t-first)//width)
                energy[i].append(sample)
                windows[i]['ready_ns'] = max(windows[i]['ready_ns'], ready)
        for i, part in enumerate(windows):
            part['offset_s'] = (part['start_ns']-first)/1e9
            part['span_s'] = round((part['end_ns']-part['start_ns'])/1e9, 4)
            for name in ('right_deg', 'transverse_deg', 'gyro_max_gap_s', 'gravity_max_gap_s'):
                part[name] = round(part[name], 4)
            rows = energy[i]
            if rows:
                if rolling and part['end_ns'] - part['start_ns'] == width:
                    part['rolling'] = rolling(part['start_ns'], part['ready_ns'], rows)
                part['acceleration_rms_mps2'] = round(sqrt(fmean(v[1] for v in rows)), 4)
                part['horizontal_mps2'] = round(hypot(*(fmean(axis) for axis in zip(*(v[4] for v in rows)))), 5)
                gaps = [rows[0][0]-part['start_ns'], part['end_ns']-rows[-1][0]]
                gaps.extend(b[0]-a[0] for a, b in zip(rows, rows[1:]))
                part['accel_max_gap_s'] = round(max(max(gaps)/1e9, max(v[5] for v in rows)), 5)
                if len(rows) > 1:
                    # High-pass energy at the recording rate. No differences
                    # across segment boundaries or separate Assist windows.
                    square = fmean(dist(a[3], b[3])**2 for a, b in zip(rows, rows[1:]))
                    part['vibration_mps2'] = round(sqrt(.5*square), 5)
        out['segments'] = windows
        # Android uses right-handed angular velocity. A positive compass turn is clockwise.
        out.update(start_ns=first, end_ns=prev[0],
                   span_s=round((prev[0]-first)/1e9, 4), gyro_max_gap_s=round(max_dt, 4),
                   right_deg=round(-degrees(yaw), 3), transverse_deg=round(degrees(transverse), 3))
    return out


class SensorLog:
    def __init__(self, windows, rolling=None):
        self.windows = windows
        self.rolling = rolling
        self.network = {}
        self.observations = {}
        self.results = Counter()
        self.replies = {}
        self.requested = {}
        self.first_gps = {}
        self.motion = []
        self.current = None
        self.samples = defaultdict(dict)
        self.received = {}
        self.latest = {}
        self.first = None

    def finish(self, complete, rollover=False):
        if self.current is None:
            return
        chunk = motion_summary(self.samples, self.received, self.rolling)
        self.motion.append(dict(id=self.current, complete=complete, **chunk))
        if rollover:
            # Bound memory on long recordings. Keep the final aligned gyro
            # endpoint and its gravity bracket for the next integral. A
            # missing sensor must also let the raw sample buffers drain.
            end = chunk.get('end_ns')
            if end is not None and end > self.first and max(self.samples['gyro'])-end < 60_000_000_000:
                gravity = max(t for t in self.samples['gravity'] if t < end)
                for name, stream in self.samples.items():
                    for t in list(stream):
                        if t < (gravity if name == 'gravity' else end) or (name == 'accel' and t == end):
                            del stream[t], self.received[name, t]
                self.first = end
                return
        self.current = None
        self.samples.clear()
        self.received.clear()
        self.latest.clear()
        self.first = None

    def observe(self, row):
        kind = row['type']
        if kind == 'assistRequest' and row.get('kind') == 2:
            self.requested[row['id']] = row['bootNs']
        elif kind == 'fix' and not row.get('mock') and not excluded(self.windows, row.get('utcMs')):
            key = row.get('id')
            if key in self.requested and row.get('elapsedNs', -1) >= self.requested[key]:
                self.first_gps.setdefault(key, row)
        elif kind == 'assistReply' and row['kind'] == 2:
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
            # A full window with no gyro or gravity separates two integrals,
            # even if the accelerometer kept running throughout the outage.
            sensor = row['sensor']
            gap = sensor in ('gyro', 'gravity') and t-self.latest.get(sensor, t) >= WINDOW_NS
            if self.samples and (gap or any(self.last_wall < end and start <= wall for start, end in self.windows)):
                self.finish(False)
                self.current = row['id']
            if self.first is not None and t-self.first >= 60_000_000_000:
                self.finish(True, rollover=True)
                self.current = row['id']
            v = tuple(row.get(k) for k in ('x', 'y', 'z'))
            if all(x is not None and isfinite(x) for x in v):
                if self.first is None:
                    self.first = t
                self.latest[sensor] = max(self.latest.get(sensor, t), t)
                self.samples[sensor][t] = v
                self.received[sensor, t] = max(t, row['bootNs'])
                self.last_wall = wall

    def summary(self, gps=()):
        self.finish(False)
        if not (self.results or self.motion):
            return None
        # Current is an Android request type. The observation can predate
        # that request. Measure its age on the phone's monotonic clock.
        for t, p in self.network.items():
            r = self.observations[t]
            start = self.requested.get(p['id'])
            if start is not None:
                p['delivery_s'] = round((r['bootNs']-start)/1e9, 3)
                p['sample_s'] = round((t-start)/1e9, 3)
            if 'requestNs' in r:
                p['lookup_ms'] = round((r['bootNs']-r['requestNs'])/1e6, 1)
                p['predates_lookup'] = t < r['requestNs']
            first = self.first_gps.get(p['id'])
            if first:
                p['before_first_gps_s'] = round((first['bootNs']-r['bootNs'])/1e9, 3)
                if 'utcMs' in r and 'utcMs' in first:
                    # UTC and elapsed time need not have the same origin
                    # for the two Android providers, especially after sleep.
                    p['utc_minus_gps_ms'] = round((r['utcMs']-first['utcMs'])
                                                  - (t-first['elapsedNs'])/1e6, 1)
        missing = {p['id'] for p in self.network.values() if self.replies.get(p['id']) is False}
        return dict(network_results=dict(self.results), distinct_network_positions=len(self.network),
                    new_network_with_no_gps_reply_fix=len(missing), positions=list(self.network.values()),
                    motion=self.motion, **cross_check(gps, self.observations, self.motion, self.windows))
