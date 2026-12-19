#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure changes to delay at a public arrival or an intermediate timing point."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
import csv
from datetime import date
import io
from itertools import product
from pathlib import Path
from struct import pack

from dwell_delays import delta, minute


# Use winter days so that the archive clock agrees with the public timetable.
# Retain a margin for the previous call and late reports on either side.
START, END = 10*60, 17*60


def many(x):
    return x if isinstance(x, list) else (x,) if isinstance(x, dict) else ()


def clock(t):
    return minute(t)*60 + (int(t[6:]) if len(t) > 5 else 0)


def update(trains, day, ts, points=None):
    if ts.get('ssd') != day or not ts.get('rid'):
        return
    for loc in many(ts.get('Location')):
        if not loc.get('tpl'):
            continue
        if not (loc.get('pta') or loc.get('ptd')):
            if points is not None and loc.get('wtp'):
                key = (clock(loc['wtp'])/60, loc['tpl'])
                table = points[ts['rid']]
                table.setdefault(key, None)
                event = loc.get('pass') or {}
                if event.get('atRemoved') in (True, 'true', '1'):
                    table[key] = None
                elif event.get('at'):
                    table[key] = minute(event['at'])
            continue
        sa, sd = (minute(loc[k]) if loc.get(k) else None for k in ('pta', 'ptd'))
        when = clock(loc.get('wta') or loc.get('wtd') or loc.get('pta') or loc['ptd'])
        # A later message can supply only one actual, or withdraw it.
        # Retain calls with forecasts only as boundaries between movements.
        key = (when, loc['tpl'], sa, sd)
        state = trains[ts['rid']].setdefault(key, [None, None, False])
        if 'can' in loc:
            state[2] = loc['can'] in (True, 'true', '1')
        for i, kind in enumerate(('arr', 'dep')):
            event = loc.get(kind)
            if not isinstance(event, dict):
                continue
            if event.get('atRemoved') in (True, 'true', '1'):
                state[i] = None
            elif event.get('at'):
                state[i] = minute(event['at'])


def legs(trains, stats, points=None):
    for rid, calls in trains.items():
        intermediate = points.get(rid, {}) if points is not None else None
        ordered = sorted(calls, key=lambda k: k[0])
        times = Counter(k[0] for k in ordered)
        previous = None
        for x, y in zip(ordered, ordered[1:]):
            _, station, _, sd = x
            _, other, sa, _ = y
            _, departure, cancelled = calls[x]
            arrival, _, withdrawn = calls[y]
            before, previous = previous, None
            if sd is None or cancelled or times[x[0]] != 1:
                continue
            if departure is not None:
                previous = sd, departure
            if not START <= sd < END:
                continue
            if sa is None or withdrawn or times[y[0]] != 1 or station == other or not 0 < sa-sd <= 60:
                stats['outside_pair'] += 1
                continue
            if intermediate is not None:
                # Choose the scheduled point before inspecting its actual.
                # Neither actual arrival nor its availability is an input.
                mid = .5*(sd+sa)
                point = min((k for k in intermediate if sd < k[0] < sa),
                            key=lambda k: (abs(k[0]-mid), k), default=None)
                if point is None:
                    stats['no_point'] += 1
                    continue
                sa, arrival = point[0], intermediate[point]
            if departure is None or arrival is None:
                stats['incomplete'] += 1
                continue
            if delta(arrival, departure) < 0:
                stats['reversed'] += 1
                continue
            delay = delta(departure, sd)
            trend = None
            if before and 0 < sd-before[0] <= 60 and delta(departure, before[1]) >= 0:
                trend = delay - delta(before[1], before[0])
            stats['used'] += 1
            yield sa-sd, delay, trend, delta(arrival, sa)-delay


def scan(root, day):
    import orjson
    import zstandard
    if date.fromisoformat(day).month not in (1, 2, 11, 12):
        raise ValueError('Select a winter service day')
    trains, points, stats = defaultdict(dict), defaultdict(dict), Counter()
    archives = sorted(root.glob(day+'T*.jsonl.zst'))
    for hour in range(7, 23):
        batch = [p for p in archives if int(p.name[11:13]) == hour]
        if not batch:
            raise ValueError(f'Missing archive for {day} hour {hour}')
        for path in batch:
            with path.open('rb') as src, zstandard.ZstdDecompressor(max_window_size=2**28).stream_reader(src) as stream:
                for line in io.BufferedReader(stream):
                    if b'\\"TS\\"' not in line:
                        continue
                    try:
                        message = orjson.loads(orjson.loads(line)['data']['bytes'])
                    except orjson.JSONDecodeError:
                        stats['malformed'] += 1
                        continue
                    for train in many(message.get('uR', {}).get('TS')):
                        update(trains, day, train, points)
    for name, via in [('arrival', None), ('pass', points)]:
        counts = Counter(legs(trains, stats, via))
        if not counts:
            raise ValueError('Missing actual events')
        print(day, name, 'services', len(trains), dict(stats), flush=True)
        yield name, counts
        stats.clear()


def extract(args):
    args.output.mkdir(mode=0o700, parents=True, exist_ok=True)
    for day in args.day:
        for name, counts in scan(args.root, day):
            out = args.output / (name+'-'+date.fromisoformat(day).isoformat()+'.csv')
            with out.open('x') as stream:
                writer = csv.writer(stream)
                writer.writerow(('minutes', 'delay', 'change', 'extra', 'count'))
                for k, n in counts.items():
                    writer.writerow((*k, n))


def read(paths):
    result = Counter()
    for path in paths:
        with path.open() as stream:
            for r in csv.DictReader(stream):
                result[float(r['minutes']), int(r['delay']), int(r['change']) if r['change'] else None,
                       float(r['extra'])] += int(r['count'])
    return result


def coarsen(counts, step):
    """Round both known departures. Keep the actual target at full resolution."""
    if step <= 0 or step % 2 == 0:
        raise ValueError('Use a positive odd number of minutes')
    def rounded(x):
        return ((x+step//2)//step)*step
    result = Counter()
    for (minutes, delay, change, y), count in counts.items():
        now = rounded(delay)
        trend = None if change is None else now-rounded(delay-change)
        # Keep the error in the starting clock in the outcome. Using y
        # directly would reveal the exact starting delay to the forecast.
        result[minutes, now, trend, y+(delay-now)] += count
    return result


def features(minutes, delay, change):
    # Group rare contexts only for the historical trial. All observed
    # outcomes, including recoveries and very long delays, keep their mass.
    duration = sum(minutes >= t for t in (3, 5, 10, 15, 30))
    late = sum(delay >= t for t in (0, 1, 3, 5, 10, 15, 30))
    recent = 'unknown' if change is None else sum(change >= t for t in (-1, 0, 1, 2, 5))
    return duration, late, recent


class Law:
    """Energy score for the discrete delay change, in minutes."""
    def __init__(self, masses):
        total = sum(masses.values())
        self.outcomes = sorted(masses)
        self.cdf, self.moment = [0.], [0.]
        self.self_cost = 0.
        for x in self.outcomes:
            p = masses[x]/total
            self.self_cost += p*(self.cdf[-1]*x-self.moment[-1])
            self.cdf.append(self.cdf[-1]+p)
            self.moment.append(self.moment[-1]+x*p)

    def score(self, y):
        i = bisect_left(self.outcomes, y)
        lo = self.cdf[i]
        hi = self.cdf[i+1] if i < len(self.outcomes) and self.outcomes[i] == y else lo
        energy = y*(2*lo-1)+self.moment[-1]-2*self.moment[i]-self.self_cost
        # Integrate the randomized probability rank across the actual
        # minute. A perfectly predicted integer ties the whole interval.
        def covered(q):
            a, b = .5*(1-q), .5*(1+q)
            if hi == lo:
                return float(a <= lo <= b)
            return max(0., min(b, hi)-max(a, lo))/(hi-lo)
        return (energy, *(covered(q) for q in (.5, .8, .9, .95)))


def models(minutes, delay, change):
    key = features(minutes, delay, change)
    yield 'duration', key[:1]
    yield 'delay', key[:2]
    # Compare trend with the simple fact that a previous departure exists.
    # Both use the same parent distribution.
    yield 'history', key[:2]+('present' if change is not None else 'absent',)
    yield 'trend', key


def histograms(training):
    hist = defaultdict(Counter)
    for (minutes, delay, change, y), count in training.items():
        hist[()][y] += count
        for _, key in models(minutes, delay, change):
            hist[key][y] += count
    return hist


def pack_prior(training, event, step):
    """Private replay fixture. Save the trend model and its parents before smoothing."""
    hist = histograms(training)
    if not hist:
        raise ValueError('Supply training observations')
    # DP01: global, then duration, then duration and delay, then all three.
    # An empty slice inherits the parent. The history control is a separate trial.
    axes = range(6), range(8), (*range(6), 'unknown')
    offsets, values = [], bytearray()
    for key in (k for n in range(4) for k in product(*axes[:n])):
        offsets.append(len(values))
        for y, count in sorted(hist[key].items()):
            if y*2 != int(y*2) or count <= 0:
                raise ValueError('Use positive counts and half-minute outcomes')
            values += pack('<hB', int(y*2), min(255, count))
            if count >= 255:
                values += pack('<I', count)
    offsets.append(len(values))
    head = pack('<4sHH', b'DP01', ('arrival', 'pass').index(event), step)
    return head+pack('<392I', *offsets)+values


def evaluate(training, validation, shrink=200):
    if not training or not validation:
        raise ValueError('Supply training and check observations')
    hist = histograms(training)
    laws = {}
    def model(key):
        if key not in laws:
            counts = hist[key].copy()
            if key:
                parent = model(key[:-1])
                for i, x in enumerate(parent.outcomes):
                    counts[x] += shrink*(parent.cdf[i+1]-parent.cdf[i])
            laws[key] = Law(counts)
        return laws[key]
    results = defaultdict(Counter)
    for (minutes, delay, change, y), count in validation.items():
        groups = ['all', 'under5' if delay < 5 else '5-14' if delay < 15 else '15+',
                  '<5min' if minutes < 5 else '5-14min' if minutes < 15 else '15-60min']
        if change is not None:
            groups.append('recent+2' if change >= 2 else 'recent-2' if change <= -2 else 'steady')
        for name, key in models(minutes, delay, change):
            score = model(key).score(y)
            for group in groups:
                s = results[group, name]
                s['n'] += count
                s['extra5'] += count*(y >= 5)
                s['recover2'] += count*(y <= -2)
                for j, value in enumerate(score):
                    s[j] += count*value
    return results


def report(args):
    inputs = [p.stem.partition('-') for p in args.train+args.check]
    if len({k for k, _, _ in inputs}) != 1:
        raise ValueError('Use one type of event')
    names = [date.fromisoformat(day) for _, _, day in inputs]
    if len(set(names)) != len(names):
        raise ValueError('Use separate days once each')
    training = coarsen(read(args.train), args.step)
    results = evaluate(training, coarsen(read(args.check), args.step))
    if args.pack:
        blob = pack_prior(training, inputs[0][0], args.step)
        with args.pack.open('xb') as f:
            f.write(blob)
        print('Training prior bytes:', len(blob))
    print('group model n P(extra>=5)% P(recover>=2)% ES_min coverage% 50/80/90/95')
    for key, s in sorted(results.items()):
        n = s['n']
        print(*key, n, *(round(100*s[k]/n, 3) for k in ('extra5', 'recover2')), round(s[0]/n, 5),
              *(round(100*s[i]/n, 2) for i in range(1, 5)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    cmd = parser.add_subparsers(required=True)
    p = cmd.add_parser('extract')
    p.add_argument('root', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--day', nargs='+', required=True)
    p.set_defaults(fn=extract)
    p = cmd.add_parser('report')
    p.add_argument('--train', nargs='+', type=Path, required=True)
    p.add_argument('--check', nargs='+', type=Path, required=True)
    p.add_argument('--step', type=int, default=1, help='Round the known departure delays to this odd number of minutes')
    p.add_argument('--pack', type=Path, help='Save the training prior for offline trials')
    p.set_defaults(fn=report)
    args = parser.parse_args()
    args.fn(args)
