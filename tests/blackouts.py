#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Controlled GPS outages and a reproducible fit of the badge motion prior."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
import json
from math import isfinite
from pathlib import Path
import random
from statistics import fmean
from struct import pack
from fusion_lab import group, metrics


BASE = (3., 3., .54, 90., 120., 45., .5)
NAMES = ('slow_scatter', 'fast_scatter', 'rate_sigma', 'speed_s', 'pace_s', 'process_s', 'future_hold')
LEVELS = (50, 80, 90, 95)
HORIZONS = (30, 60, 120, 300, 600, 1800)


def candidates(samples, seed):
    """Stratify each axis, plus single-factor runs to expose interactions."""
    yield BASE
    for i, limits in enumerate(((1.5, 6), (1.5, 6), (.27, 1.08), (30, 120), (90, 240), (15, 120), (0, 1))):
        for value in limits:
            yield BASE[:i]+(value,)+BASE[i+1:]
    rng = random.Random(seed)
    axes = []
    for lo, hi in ((1.5, 7.), (1.5, 7.), (.25, 1.25), (20, 120), (120, 300), (10, 120), (0, 1)):
        axis = [round(lo+(i+rng.random())*(hi-lo)/samples, 5) for i in range(samples)]
        rng.shuffle(axis)
        axes.append(axis)
    yield from zip(*axes)


def plan(args):
    if args.stride < 30 or args.stride > 86400 or args.stride % 15:
        raise ValueError('Specify a multiple of 15 seconds from 30 to 86400')
    if args.selection:
        frozen = json.loads(args.selection.read_text())
        if frozen['columns'] != list(NAMES) or frozen['baseline'] != list(BASE):
            raise ValueError('The field settings have changed since the fit')
        settings = [BASE, frozen['setting']]
    else:
        if not 0 <= args.samples <= 1009:
            raise ValueError('Select 0 to 1009 random samples')
        settings = list(candidates(args.samples, args.seed))
    print(args.stride, len(settings))
    for setting in settings:
        print(*setting)


@dataclass(frozen=True)
class Case:
    leg: int
    cut: int
    horizon: int
    receiver: str
    utc: int
    age: int
    phase: str


def measurements(lines, n):
    samples, totals = defaultdict(dict), Counter()
    for line in lines:
        r = line.split()
        if not r:
            continue
        if r[0] == 'Absent':
            totals['absent_legs'] += 1
        if r[0] == 'Origins':
            for key, x in zip(('cutoffs', 'no_prefix', 'no_targets', 'used'), r[2:], strict=True):
                totals[key] += int(x)
        if r[0] != 'Gap':
            continue
        _, leg, arm, cut, h, badge, t, age, phase, status, *other = r
        q = Case(int(leg), int(cut), int(h), 'badge' if int(badge) else 'phone', int(t), int(age), phase)
        if q.horizon not in HORIZONS or not 0 <= q.utc-q.cut-q.horizon*1000 < 1000 or q.utc-q.cut > q.age:
            raise ValueError('Reference outside blackout or input after cutoff')
        i = int(arm)
        if i in samples[q] or not 0 <= i < n:
            raise ValueError('Duplicate or unexpected prediction')
        if status == 'missing':
            totals[f'missing_{i}'] += 1
            samples[q][i] = None
        else:
            score, rank = map(float, other[:2])
            if status not in ('0', '1') or not (isfinite(score) and 0 <= rank <= 1.00001):
                raise ValueError('Invalid prediction')
            samples[q][i] = (int(status), score, rank)
    if not samples or any(len(row) != n for row in samples.values()):
        raise ValueError('Incomplete paired trial')
    return samples, totals


def losses(samples, n):
    # Optimize the same complete support throughout. Reject a setting that
    # drops a target, loses coverage of the graph or hides a difficult case.
    valid = [True]*n
    by_h = defaultdict(list)
    for case, row in samples.items():
        if case.receiver != 'phone' or row[0] is None or row[0][0]:
            continue
        by_h[case.horizon].append(row)
        for i, value in row.items():
            if value is None or value[0]:
                valid[i] = False
    if not by_h:
        raise ValueError('Supply complete development forecasts')
    values = {}
    for i in range(n):
        if not valid[i]:
            continue
        relative, calibration = [], []
        for h, rows in sorted(by_h.items()):
            energy, *coverage = metrics([r[i][1:] for r in rows])
            relative.append(energy / fmean(r[0][1] for r in rows))
            calibration.append(fmean(abs(a-b)/100 for a, b in zip(coverage, LEVELS)))
        values[i] = fmean(relative), fmean(calibration)
    return values


def winner(values):
    # A coverage improvement on its own can reward indiscriminate widening.
    feasible = [i for i, (es, err) in values.items() if es <= values[0][0] and err <= values[0][1]]
    return min(feasible, key=lambda i: (sum(values[i]), i))


def settings(path):
    with path.open() as f:
        step, n = map(int, next(f).split())
        rows = [tuple(map(float, s.split())) for s in f]
    if not n or len(rows) != n or rows[0] != BASE or any(len(x) != len(BASE) or not all(map(isfinite, x)) for x in rows):
        raise ValueError('Expected the field baseline and the complete plan')
    return step, rows


def checked(plan, results):
    """Match the actual binary32 settings, leg intervals and completion marker to the run."""
    step, params = settings(plan)
    n = len(params)
    windows, actual, headers, done = [], [], [], []

    def data(stream):
        for line in stream:
            if line.startswith('Plan '):
                headers.append(tuple(map(int, line.split()[1:])))
            elif line.startswith('Setting '):
                actual.append(tuple(map(float, line.split()[1:])))
            elif line.startswith('Window '):
                lo, hi = map(int, line.split()[1:])
                if lo >= hi or (windows and windows[-1][1] > lo):
                    raise ValueError('Use disjoint train windows in time order')
                windows.append((lo, hi))
            elif line.startswith('Finished '):
                done.append(int(line.split()[1]))
            else:
                yield line

    with results.open() as f:
        samples, totals = measurements(data(f), n)
    if headers != [(step, n)] or len(actual) != n or any(
            len(a) != len(p) or pack('7f', *a) != pack('7f', *p) for a, p in zip(actual, params)):
        raise ValueError('Use the plan that generated these results')
    if not windows or done != [len(windows)]:
        raise ValueError('Incomplete run')
    for c in samples:
        if not 0 <= c.leg < len(windows):
            raise ValueError('Unknown leg')
        lo, hi = windows[c.leg]
        if not lo <= c.utc-c.age <= c.cut < c.utc < hi or c.cut % (1000*step):
            raise ValueError('Observation outside its train interval or off the trial clock')
    return params, samples, totals, (windows[0][0], windows[-1][1])


def fit(args):
    params, samples, totals, (start, end) = checked(args.plan, args.results)
    if totals['absent_legs']:
        raise ValueError('Resolve the service choices before fitting')
    loss = losses(samples, len(params))
    i = winner(loss)
    print(dict(totals))
    print('Eligible', len(loss), 'of', len(params), 'baseline', loss[0], 'winner', i, loss[i])
    print(dict(zip(NAMES, params[i])))
    with args.output.open('x') as out:
        json.dump(dict(start=start, end=end, baseline=BASE,
                       setting=params[i], columns=NAMES, index=i, losses=loss), out, indent=2)


def compare(samples, i):
    groups, missing = defaultdict(list), Counter()
    for case, row in samples.items():
        a, b = row[0], row[i]
        if a is None or b is None:
            missing[case.receiver] += 1
            continue
        scope = 'partial' if a[0] or b[0] else 'complete'
        for name in ('all', f'{case.horizon}s', f'age-{group(case.age)}', case.phase, f'leg-{case.leg}'):
            groups[case.receiver, scope, name].append((a[1:], b[1:]))
    return groups, missing


def report(args):
    params, samples, totals, (start, end) = checked(args.plan, args.results)
    if args.selection:
        frozen = json.loads(args.selection.read_text())
        if not (end <= frozen['start'] or start >= frozen['end']):
            raise ValueError('Use a separate journey for validation')
        if (len(params) != 2 or list(params[1]) != frozen['setting'] or list(BASE) != frozen['baseline']
                or frozen['columns'] != list(NAMES)):
            raise ValueError('Supply the frozen settings')
        i = 1
    else:
        i = args.index
    if not 0 <= i < len(params):
        raise ValueError('Choose an index in the plan')
    groups, missing = compare(samples, i)
    print(dict(totals), 'unpaired', dict(missing))
    print('receiver scope group n (energy_m coverage% 50/80/90/95) baseline and trial', i)
    for keys, values in sorted(groups.items()):
        print(*keys, len(values), *(tuple(round(x, 2) for x in metrics(rs)) for rs in zip(*values)))


def trial_results(lines):
    """Check that the controls receive identical measurements at each horizon."""
    windows, seen, dose, completed = [], set(), {}, []
    def rows():
        for line in lines:
            fields = line.split()
            if not fields:
                continue
            if fields[0] == 'Trial':
                raise ValueError('Use one trial per report')
            if fields[0] == 'Window':
                lo, hi = map(int, fields[1:])
                if lo >= hi or (windows and windows[-1][1] > lo):
                    raise ValueError('Use disjoint train windows')
                windows.append((lo, hi))
            if fields[0] == 'Finished':
                completed.append(int(fields[1]))
            if fields[0] == 'Motion':
                leg, arm, cut, h, count, skipped, latest = map(int, fields[1:])
                key = leg, cut, h, arm
                if (key in dose or min(count, skipped) < 0 or bool(count+skipped) != bool(latest)
                        or (latest and not cut < latest <= cut+h*1000)):
                    raise ValueError('Invalid motion delivery time or count')
                dose[key] = count, skipped, latest
            if fields[0] == 'Origins':
                seen.add(int(fields[1]))
            yield line
    lines = iter(lines)
    header = next((s.split() for s in lines if s.startswith('Trial ')), [])
    if len(header) < 5:
        raise ValueError('Missing trial')
    _, step, source, *names = header
    step = int(step)*1000
    if step < 30000 or step % 15000 or names[0] != 'field' or len(names) != len(set(names)):
        raise ValueError('Invalid comparisons')
    samples, totals = measurements(rows(), len(names))
    if completed != [len(windows)] or not windows or seen != set(range(len(windows))):
        raise ValueError('Incomplete trial or unresolved services')
    groups = defaultdict(list)
    for c, row in samples.items():
        if not 0 <= c.leg < len(windows):
            raise ValueError('Unknown train')
        lo, hi = windows[c.leg]
        if not lo <= c.utc-c.age <= c.cut < c.utc < hi or c.cut % step:
            raise ValueError('Invalid reference time')
        if any(row[i] != row[0] for i, name in enumerate(names) if name.endswith('neutral')):
            raise ValueError('Neutral control changed a forecast')
        extra = []
        if source in ('M', 'J', 'K', 'R'):
            entries = [dose.get((c.leg, c.cut, c.horizon, i)) for i in range(len(names))]
            if (None in entries or entries[0] != (0, 0, 0) or
                    len({(n+s, t) for n, s, t in entries[1:]}) != 1):
                raise ValueError('Inconsistent motion inputs')
            extra.append('with-turns' if sum(entries[1][:2]) else 'no-turns')
        if any(v is None for v in row.values()):
            totals['unpaired_'+c.receiver] += 1
            continue
        scope = 'partial' if any(v[0] for v in row.values()) else 'complete'
        for part in ('all', f'{c.horizon}s', f'age-{group(c.age)}', f'leg-{c.leg}', c.phase, *extra):
            groups[c.receiver, scope, part].append(row)
    return names, groups, totals


def trial(args):
    with args.results.open() as f:
        names, groups, totals = trial_results(f)
    print(dict(totals))
    print('receiver scope group n arm mean_energy_m coverage% 50/80/90/95')
    for key, rows in sorted(groups.items()):
        for i, name in enumerate(names):
            print(*key, len(rows), name, *(round(x, 2) for x in metrics([r[i][1:] for r in rows])))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    cmd = parser.add_subparsers(required=True)
    p = cmd.add_parser('plan')
    p.add_argument('--samples', type=int, default=24)
    p.add_argument('--seed', type=int, default=1219)
    p.add_argument('--stride', type=int, default=120)
    p.add_argument('--selection', type=Path)
    p.set_defaults(fn=plan)
    p = cmd.add_parser('trial', help='Compare matched motion trials during GPS gaps')
    p.add_argument('results', type=Path)
    p.set_defaults(fn=trial)
    for name, fn in [('fit', fit), ('report', report)]:
        p = cmd.add_parser(name)
        p.add_argument('plan', type=Path)
        p.add_argument('results', type=Path)
        if name == 'fit':
            p.add_argument('output', type=Path)
        else:
            group_arg = p.add_mutually_exclusive_group()
            group_arg.add_argument('--selection', type=Path)
            group_arg.add_argument('--index', type=int, default=1)
        p.set_defaults(fn=fn)
    args = parser.parse_args()
    args.fn(args)
