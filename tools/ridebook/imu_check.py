#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare train motion with phone GPS on the sensor clock. Report statistics and signal gaps."""
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
import json
from math import isfinite, sqrt
from pathlib import Path
from statistics import median

from phone_gnss import replay_rows
from phone_link import AssistLog
from phone_sensor_check import Reference, wrap
from phone_sensors import SensorLog
from utc_windows import instant


def speed_bracket(ref, start, end, lo, hi):
    """Use a GPS bracket for the entire interval, including its fractional ends."""
    a, b = ref.bracket(start), ref.bracket(end)
    if not a or not b:
        return 'no_bracket'
    i, j = a[0], b[1]
    times = ref.times[i:j+1]
    if any(v-u > 2_000_000_000 for u, v in zip(times, times[1:])):
        return 'gps_gap'
    gps = [ref.gps[t] for t in times]
    if any(not lo <= f['utcMs'] < hi for f in gps):
        return 'boundary'
    if why := ref.available(i, j):
        return why
    speeds = [f.get('speedMps') for f in gps]
    if any(v is None or not isfinite(v) or v < 0 for v in speeds):
        return 'missing_speed'

    def velocity(bracket):
        left, right, frac = bracket
        return (1-frac)*speeds[left-i] + frac*speeds[right-i]

    motion = 'moving' if min(speeds) >= 5 else 'stopped' if max(speeds) < 1 else 'slow'
    change = (velocity(b)-velocity(a))*1e9/(end-start)
    return motion, change


def compare(ref, s, lo, hi):
    info = speed_bracket(ref, s['start_ns'], s['end_ns'], lo, hi)
    if isinstance(info, str):
        return info
    motion, change = info
    row = dict(state=motion, change=change, vibration=s.get('vibration_mps2'),
               horizontal=s.get('horizontal_mps2'), yaw=s['right_deg'], tilt=s['transverse_deg'])
    if motion == 'moving':
        turn = dict(s)
        if ref.course(turn) == 'paired':
            row['turn'] = turn['gps_turn_deg']
    return row


def contrast(high, low):
    """Chance that a sample from the first class ranks higher. Split equal ranks."""
    high = [v for v in high if v is not None]
    low = sorted(v for v in low if v is not None)
    out = dict(n_high=len(high), n_low=len(low))
    if high and low:
        wins = sum(bisect_left(low, v) + bisect_right(low, v) for v in high)
        out.update(median_high=median(high), median_low=median(low),
                   auc=round(wins/(2*len(high)*len(low)), 4))
    return out


def summary(rows):
    moving = [s for s in rows if s['state'] == 'moving']
    turns = [s for s in moving if 'turn' in s]
    bends = [s for s in turns if abs(s['turn']) >= 5]
    errors = sorted(abs(s['yaw']-s['turn']) for s in turns)
    out = dict(paired=len(rows), moving=len(moving), course=len(turns), bends=len(bends),
               same_sign=sum(s['yaw']*s['turn'] > 0 for s in bends))
    if turns:
        out.update(median_error_deg=round(median(errors), 3), p90_error_deg=round(errors[(9*len(errors)-1)//10], 3))
    stopped = [s['vibration'] for s in rows if s['state'] == 'stopped' and s['vibration'] is not None]
    out['moving_vs_stopped'] = contrast([s['vibration'] for s in moving], stopped)
    # ActivityNoise::ratio, vibration alone. Equal Student densities at
    # the midpoint in log space between rest and 30 m/s. Trust scales
    # the strength of the preference, while the crossover stays fixed.
    rolling = .018 + (.075-.018)*30**2/(2.5**2+30**2)
    crossover = sqrt((.001+.018)*(.001+rolling))-.001
    out['stopped_favours_30_mps'] = sum(v > crossover for v in stopped)
    steady = [s['horizontal'] for s in moving if abs(s['change']) <= .1]
    for key, sign in [('brake', -1), ('accelerate', 1)]:
        out[key+'_vs_steady'] = contrast([s['horizontal'] for s in moving if sign*s['change'] >= .35], steady)
    return out


def outages(ref, segments, windows):
    """Compare net headings across real GPS gaps. Approximate the two end fractions."""
    ends = [s['end_ns'] for s in segments]
    for a, b in zip(ref.times, ref.times[1:]):
        if b-a < 30_000_000_000:
            continue
        first, last = ref.gps[a], ref.gps[b]
        if not any(lo <= first['utcMs'] < last['utcMs'] < hi for lo, hi in windows):
            continue
        row = dict(seconds=round((b-a)/1e9, 2), shared=bool(first.get('shared') or last.get('shared')))
        if all((r.get('speedMps') or 0) >= 5 and r.get('bearingDeg') is not None
               and isfinite(r['bearingDeg']) for r in (first, last)):
            row['gps_deg'] = round(wrap(last['bearingDeg']-first['bearingDeg']), 2)
        at, yaw, low, covered = a, 0., 0, 0
        for i in range(bisect_right(ends, a), len(segments)):
            s = segments[i]
            start, end = s['start_ns'], s['end_ns']
            if start >= b:
                break
            if max(start, a) < at:
                raise ValueError('Overlapping motion segments')
            dt = min(b, end)-max(a, start)
            if max(s['gyro_max_gap_s'], s['gravity_max_gap_s']) <= .2:
                covered += dt
                yaw += s['right_deg']*dt/(end-start)
                if s['transverse_deg'] <= 6:
                    low += dt
            at = end
        row.update(covered_s=round(covered/1e9, 2), low_tilt_s=round(low/1e9, 2))
        if covered == b-a:
            row['gyro_deg'] = round(yaw, 2)
        yield row


def audit(gps, chunks, windows):
    ref = Reference(gps, [])
    if not ref.times:
        raise ValueError('Supply continuous GPS and motion')
    # UTC identifies the leg. Compare the instruments on elapsed time only.
    origin = ref.gps[ref.times[0]]['utcMs']*1_000_000-ref.times[0]
    groups, counts = defaultdict(list), Counter()
    for chunk in chunks:
        for s in chunk.get('segments', ()):
            counts['segments'] += 1
            a, b = ((origin+s[t])//1_000_000 for t in ('start_ns', 'end_ns'))
            leg = next((k for k, (lo, hi) in enumerate(windows) if lo <= a and b < hi), None)
            if leg is None:
                counts['outside'] += 1
                continue
            if s['end_ns']-s['start_ns'] != 3_000_000_000:
                counts['short'] += 1
                continue
            row = compare(ref, s, *windows[leg])
            if isinstance(row, str):
                counts[row] += 1
                continue
            counts['paired'] += 1
            band = 'low_tilt' if row['tilt'] <= 6 else 'high_tilt'
            for k in ('all', str(leg)):
                groups[k, 'any'].append(row)
                groups[k, band].append(row)
    if not counts['paired']:
        raise ValueError('No paired GPS and motion intervals in these windows')
    result = defaultdict(dict)
    for (leg, band), rows in groups.items():
        result[leg][band] = summary(rows)
    segments = [s for chunk in chunks for s in chunk.get('segments', ())]
    if any(a['end_ns'] > b['start_ns'] for a, b in zip(segments, segments[1:])):
        raise ValueError('Use one ordered stream of motion segments')
    return dict(counts=dict(counts), groups=result, gaps=list(outages(ref, segments, windows)))


def inspect(path, windows):
    sensors, link, gps = SensorLog([]), AssistLog(), {}
    with path.open('rb') as f:
        for r in replay_rows(f):
            if r['type'] == 'start' and r.get('requestsOnly'):
                raise ValueError('Use a continuous GPS recording')
            if r['type'] == 'start' or r['type'].startswith('assist'):
                link.observe(r)
            if r['type'].startswith('motion'):
                sensors.observe(r)
            if r['type'] == 'fix' and not r.get('mock'):
                gps[r['elapsedNs']] = r
    sensors.finish(False)
    for r in gps.values():
        if link.shared(r):
            r['shared'] = True
    return audit(gps.values(), sensors.motion, windows)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('phone', type=Path)
    p.add_argument('--window', type=instant, nargs=2, action='append', required=True, metavar=('FROM', 'UNTIL'))
    args = p.parse_args()
    windows = args.window
    if any(a >= b for a, b in windows) or any(b > c for (_, b), (c, _) in zip(windows, windows[1:])):
        p.error('Use ordered, disjoint train windows')
    print(json.dumps(inspect(args.phone, windows), indent=2, allow_nan=False))
