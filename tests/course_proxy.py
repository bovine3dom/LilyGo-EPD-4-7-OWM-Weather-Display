# SPDX-License-Identifier: GPL-3.0-only
"""Test turn direction with disjoint GPS course, position and reference epochs."""
from math import atan2, degrees, hypot, isfinite, sqrt
from random import Random
from phone_gnss import checkpoints
from phone_sensors import SensorLog


def handling(path):
    if path is None:
        return []
    log = SensorLog([])
    with path.open('rb') as f:
        for r in checkpoints(f):
            if r is None:
                raise ValueError('Interrupted motion file')
            if r['type'] in ('motionStart', 'motion', 'motionEnd'):
                log.observe(r)
    log.finish(False)
    samples = [v for chunk in log.motion for v in chunk.get('segments', ()) if v['span_s'] == 3]
    if not samples:
        raise ValueError('Supply a separate file with three-second motion intervals')
    return samples


class CourseProxy:
    # Each 15 s block: second zero goes to scoring; seconds 1-4,
    # 6-9 and 11-14 supply pairs of endpoints. Other epochs can be GPS
    # inputs. Use each endpoint at most once.
    def __init__(self, noise=None, seed=None):
        self.pairs = {}
        self.noise = handling(noise)
        self.seed = seed

    @staticmethod
    def reserved(utc):
        return utc % 5000 // 1000 in (1, 4)

    def observe(self, r):
        if r['type'] != 'fix' or r.get('mock') or not self.reserved(r['utcMs']):
            return
        t = r['utcMs']
        heading = r.get('bearingDeg')
        if heading is None or not 0 <= heading <= 360:
            return
        sigma = r.get('bearingSigmaDeg')
        if sigma is None or not (sigma >= 0 and isfinite(sigma)):
            v = r.get('speedMps') or 0
            sigma = degrees(atan2(r.get('speedSigmaMps') or 1., max(0, v)))
        lag = max(0, (r['bootNs']-r['elapsedNs']+999999)//1000000)
        self.pairs.setdefault(t//5000, {}).setdefault(t//1000 % 5, (t, t+lag, heading, sigma))

    def turns(self, windows):
        index = 0
        # A constant gyro bias for the recording plus integrated white
        # noise. Draw once per interval, shared by every overlapping trial.
        rng = Random(self.seed) if self.seed is not None else None
        bias = rng.gauss(0, .15) if rng else 0
        for _, pair in sorted(self.pairs.items()):
            if len(pair) != 2:
                continue
            (a, u, h1, s1), (b, v, h2, s2) = pair[1], pair[4]
            ready = max(u, v)
            if not any(lo <= a and ready < hi for lo, hi, *_ in windows):
                continue
            # This is a course difference with its own error, not a sensor
            # sample. Use the same signed rotation and handling likelihood.
            yaw = (h2-h1+180) % 360-180
            if rng:
                dt = (b-a)*.001
                yaw += bias*dt + rng.gauss(0, .35*sqrt(dt))
            tilt = accel = gap = 0.
            if self.noise:
                m = self.noise[index % len(self.noise)]
                index += 1
                yaw += m['right_deg']
                tilt = m['transverse_deg']
                accel = m.get('acceleration_rms_mps2', -1)
                gap = max(m['gyro_max_gap_s'], m['gravity_max_gap_s'])
            yield a, b, ready, yaw, tilt, accel, gap, hypot(s1, s2)
