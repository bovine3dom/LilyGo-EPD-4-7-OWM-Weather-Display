#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Attribute field forecast errors after replay. Labels and speed stay on this side of the pipe."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
from math import isfinite
from pathlib import Path
from statistics import fmean

from fusion_lab import group, metrics
from service_attribution import choices


def speeds(stream):
    seen = {}
    for line in stream:
        f = line.split()
        if f[:1] == ['P'] and len(f) == 8:
            seen[int(f[1])] = float(f[6])
    times = sorted(seen)

    def lookup(t):
        i = bisect_left(times, t)
        near = min(times[max(0, i-1):i+1], key=lambda v: abs(t-v), default=None)
        return seen[near] if near is not None and abs(near-t) <= 750 else -1
    return lookup


def scores(stream, arm):
    out = {}
    for line in stream:
        f = line.split()
        if f[:2] != ['Recorded', arm]:
            continue
        key = tuple(map(int, f[2:4]))
        if key in out or f[5] not in ('missing', '0', '1'):
            raise ValueError('Duplicate target or invalid comparison')
        out[key] = (int(f[4]), f[5], None if f[5] == 'missing' else tuple(map(float, f[6:8])))
    return out


def read(stream, diary=(), speed=None):
    # Tags are overlapping diagnostics, never exclusions, training labels or
    # evidence. Geometry describes only the retained windows and prefixes.
    seen, branches, key, gap = set(), [], None, None
    for line in stream:
        f = line.split()
        if not f or f[0] not in ('Support', 'Branch', 'Gap', 'Recorded'):
            continue
        k = 2 if f[0] == 'Recorded' else 1
        current = tuple(map(int, f[k:k+2]))
        if f[0] == 'Support':
            if key is not None or current in seen:
                raise ValueError('Missing score or repeated forecast')
            key = current
            manual = int(f[4])
            omitted, local, area = map(float, f[10:])
            continue
        if current != key:
            raise ValueError('Mismatched forecast')
        if f[0] == 'Branch':
            branches.append((tuple(map(int, f[3:5])), *map(float, f[5:])))
            continue
        if f[0] == 'Gap':
            if gap:
                raise ValueError('Duplicate gap row')
            gap = tuple(map(float, f[3:]))
            continue
        if gap is None or f[1] != 'all' or f[5] not in ('missing', '0', '1'):
            raise ValueError('Use --field-reference with gap probes')
        transfer, loaded, nearest, call, dated_fit, local_fit, wait = gap
        if not all(0 <= z <= 1.0001 for z in (omitted, local+area, dated_fit+local_fit, wait)):
            raise ValueError('Invalid mass')
        leg, utc = key
        tags = ['all', f'leg-{leg}', 'transfer' if transfer else 'manual' if manual else 'automatic']
        age = int(f[4])
        result = None
        if f[5] != 'missing':
            es, rank, _, along, _, _, v, distance, sigma = map(float, f[6:])
            if not (isfinite(es) and 0 <= rank <= 1.00001 and sigma > 0):
                raise ValueError('Invalid score')
            result = (es, rank)
            if v < 0 and speed:
                v = speed(utc)
            tags.append('area' if area > .5 else 'local' if local > .5 else 'dated')
            tags.append('omitted' if omitted > .0001 else 'retained')
            # Reporting tolerance: a station throat plus three sigmas. A
            # compatible curve alone never identifies the correct railway.
            tolerance = 100 + 3*sigma
            if nearest > tolerance:
                tags.append('geometry:missing-path' if min(loaded, distance) <= tolerance else 'geometry:outside-windows')
            elif local_fit+dated_fit < .1:
                tags.append('geometry:low-weight')
            else:
                tags.append('geometry:supported')
                if along < .05 or along > .95:
                    tags.append('progress:ahead' if along < .05 else 'progress:behind')
            if v >= 0:
                if v < 1:
                    tags.append('slow')
                    if call <= 250 + 3*sigma:
                        tags.append('slow-near-call')
                        if wait < .2:
                            tags.append('low-platform-mass')
                elif v >= 5:
                    tags.append('moving')
            if diary:
                start, end, choice = diary[leg]
                if start <= utc < end:
                    kept = [(p, w) for run, p, w, _ in branches if run == choice]
                    prob = sum(p for p, _ in kept)
                    tags.append('service:absent' if not kept else 'service:low' if prob < .1 else
                                'service:dominant' if prob >= .9 else 'service:mixed')
        yield key, age, f[5], tags, result, omitted, dated_fit+local_fit
        seen.add(key)
        branches, key, gap = [], None, None
    if key is not None or not seen:
        raise ValueError('Truncated or empty replay')


def report(stream, diary=(), speed=None, trial=None):
    buckets, missing = defaultdict(list), Counter()
    for key, age, status, tags, left, lost, fit in read(stream, diary, speed):
        second, other, right = trial.pop(key) if trial is not None else (age, status, left)
        if age != second:
            raise ValueError('Different fix ages')
        if left is None or right is None:
            missing[status, other] += 1
            continue
        scope = 'partial' if '1' in (status, other) else 'complete'
        for span in ('all', group(age)):
            for tag in tags:
                anchor = (key[0], round((key[1]-age)/1000) if age >= 0 else None)
                buckets[scope, span, tag].append((left, right, lost, fit, anchor))
    if trial:
        raise ValueError('Unpaired forecasts')
    print('Missing', dict(missing))
    print('scope age tag n misses90 anchors max_misses_per_anchor omitted agreement ES coverage% 50/80/90/95',
          '| comparison' if trial is not None else '')
    for key, rows in sorted(buckets.items()):
        a, b, lost, fit, anchors = zip(*rows)
        missed = Counter(k for (_, r), k in zip(a, anchors) if r > .9)
        print(*key, len(a), sum(missed.values()), len(set(anchors)), max(missed.values(), default=0),
              round(fmean(lost), 3), round(fmean(fit), 3), *(round(v, 2) for v in metrics(a)),
              *(round(v, 2) for v in (metrics(b) if trial is not None else ())))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('trace', type=Path)
    p.add_argument('--diary', type=Path)
    p.add_argument('--samples', type=Path, help='P rows from assist_timing.py extract for reference speeds')
    p.add_argument('--compare', nargs=2, metavar=('REPLAY', 'ARM'))
    args = p.parse_args()
    diary, speed, trial = (), None, None
    if args.diary:
        with args.diary.open() as stream:
            diary = list(choices(stream))
    if args.samples:
        with args.samples.open() as stream:
            speed = speeds(stream)
    if args.compare:
        with open(args.compare[0], encoding='latin-1') as stream:
            trial = scores(stream, args.compare[1])
    with args.trace.open(encoding='latin-1') as stream:
        report(stream, diary, speed, trial)
