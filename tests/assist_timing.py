#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a private, time-ordered input file for the Assist timing replay."""
import argparse
from collections import Counter, defaultdict
import json
from math import isfinite
from pathlib import Path
from statistics import fmean
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools' / 'ridebook'))
from decode_flight import slots
from phone_gnss import badge_time_ms, checkpoints
from utc_windows import instant


def observations(stream):
    seen = set()
    for r in checkpoints(stream):
        if r is None:
            raise ValueError('Interrupted phone log')
        if r['type'] == 'start' and r.get('requestsOnly'):
            raise ValueError('Use a continuous recording')
        if r['type'] != 'fix' or r.get('mock'):
            continue
        utc = r['utcMs']
        radius = r.get('accuracyM')
        if utc in seen or radius is None or not isfinite(radius) or radius <= 0:
            continue
        seen.add(utc)
        # Android elapsed time is independent of handset wall clock changes.
        delivered = utc + max(0, (r['bootNs'] - r['elapsedNs'] + 999999) // 1000000)
        yield (utc, delivered, round(r['lat']*1e7), round(r['lon']*1e7), radius,
               r.get('speedMps', -1), r.get('bearingDeg', -1))


def extract(args):
    windows = []
    choices = []
    if args.choices:
        for r in slots(args.choices.read_bytes()):
            if not r:
                raise ValueError('Invalid choice record')
            if r.kind == 4 and r.flags & 1 and r.line <= -3 and r.utc:
                choices.append(r)
    for first, last, name in args.leg:
        lo, hi = instant(first), instant(last)
        if lo >= hi or (windows and windows[-1][1] > lo):
            raise ValueError('Use disjoint train intervals in ascending order')
        if name == '@pin':
            selected = [r for r in choices if lo <= 1000*r.utc < hi]
            if len(selected) != 1:
                raise ValueError('Supply one explicit choice in this interval')
            r = selected[0]
            windows.append((1000*r.utc, hi, -3-r.line, r.station, r.date, '-'))
        else:
            windows.append((lo, hi, -1, 0, 0, name))
    print(args.warmup * 1000, len(windows))
    for lo, hi, table, run, day, name in windows:
        print(lo, hi, table, run, day, json.dumps(name, ensure_ascii=False))

    def inside(t):
        return any(lo <= t < hi for lo, hi, *_ in windows)

    with args.phone.open('rb') as stream:
        for obs in observations(stream):
            if inside(obs[0]):
                print('P', *obs)
    # A second receiver gives independent references on the validation ride.
    used = set()
    for path in args.reference:
        for r in slots(path.read_bytes()):
            if not r or r.kind != 1 or r.flags & 64 or r.receiver_tod_ms >= 86400000:
                continue
            t = badge_time_ms(r)
            if inside(t) and t not in used and r.sigma_m and min(r.x_m, r.y_m) > -(1 << 31):
                used.add(t)
                print('B', t, r.x_m, r.y_m, r.sigma_m)


ARMS = ('none', 'early', 'arr-120', 'arr-90', 'arr-60', 'arr-30', 'arrival', 'arr+30', 'dep+30')


def summarize(lines):
    # Match each reference across all arms. Attribute overlapping windows to
    # the closest predicted arrival, with the earlier call as a tie breaker.
    observations = defaultdict(dict)
    counts = Counter()
    for line in lines:
        tokens = line.split()
        if not tokens:
            continue
        if tokens[0] in ('Leg', 'Skipped', 'Call', 'Absent'):
            counts[tokens[0]] += 1
        if tokens[0] != 'Score':
            continue
        leg, call, arm, badge, utc, offset, near, sent, age = map(int, tokens[1:10])
        outcome = None if len(tokens) == 11 else (int(tokens[10]), float(tokens[11]), float(tokens[12]))
        item = observations[badge, utc].setdefault((abs(offset), leg, call, offset, near), {})
        if arm in item:
            raise ValueError('Duplicate score')
        item[arm] = (age, sent, outcome)
    if not observations:
        raise ValueError('No references')
    groups = defaultdict(list)
    misses = Counter()
    for (badge, utc), candidates in observations.items():
        key = min(candidates)
        _, leg, call, offset, near = key
        arms = candidates[key]
        if len(arms) != len(ARMS):
            raise ValueError('Missing arm')
        receiver = 'badge' if badge else 'phone'
        absent = [ARMS[i] for i, (_, _, outcome) in arms.items() if outcome is None]
        if absent:
            misses[receiver, 'any'] += 1
            misses.update((receiver, arm) for arm in absent)
            continue
        scope = 'partial' if any(r[2][0] for r in arms.values()) else 'complete'
        age = arms[0][0]
        band = '<300s' if age < 300000 else '300-599s' if age < 600000 else '600s+'
        phase = 'approach' if offset < 0 else 'first-minute' if offset < 60000 else 'later'
        for group in ('all', 'station' if near else 'away', band, phase, f'leg-{leg}'):
            groups[receiver, scope, group].append(((leg, call), arms))
    print('Trials:', dict(counts), 'Missing:', dict(misses))
    for (receiver, scope, group), rows in sorted(groups.items()):
        print(receiver, scope, group, 'targets', len(rows), 'calls', len(set(k for k, _ in rows)))
        for i, name in enumerate(ARMS):
            values = [arms[i] for _, arms in rows]
            scores = [value[2][1] for value in values]
            ranks = [value[2][2] for value in values]
            coverage = [100*fmean(r <= p for r in ranks) for p in (.50, .80, .90, .95)]
            hits = len({k for k, arms in rows if arms[i][1]})
            print(f'  {name:8} {hits:3} {fmean(scores):8.2f}', *(f'{p:5.1f}' for p in coverage))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    cmd = parser.add_subparsers(required=True)
    make = cmd.add_parser('extract')
    make.add_argument('phone', type=Path)
    make.add_argument('--leg', nargs=3, action='append', required=True, metavar=('START', 'END', 'TRAIN'))
    make.add_argument('--choices', type=Path, help='Use @pin for a recorded selection within a leg')
    make.add_argument('--reference', type=Path, action='append', default=[])
    make.add_argument('--warmup', type=int, default=5, choices=range(15))
    make.set_defaults(run=extract)
    report = cmd.add_parser('report')
    report.add_argument('file', type=argparse.FileType('r'))
    report.set_defaults(run=lambda args: summarize(args.file))
    args = parser.parse_args()
    args.run(args)
