#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure the loss from projection onto the badge motion cells at archive precision."""
import argparse
from collections import Counter, defaultdict
from math import floor, isinf, isnan
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'ridebook'))
from darwin_progress import Law, evaluate, features, pack_prior, read


def quantized(cdf, knots, width):
    """Integrate each linear quantile segment over the original reporting bins."""
    if len(cdf) != len(knots) or cdf[0] != 0 or cdf[-1] != 1 or width <= 0:
        raise ValueError('Check the quantile grid')
    mass = Counter()
    for i, lo in enumerate(knots[:-1]):
        hi, p = knots[i+1], cdf[i+1]-cdf[i]
        if hi < lo or p <= 0:
            raise ValueError('Reversed quantiles')
        if hi == lo:
            mass[width*floor(lo/width+.5)] += p
            continue
        for j in range(floor(lo/width+.5), floor(hi/width+.5)+1):
            overlap = min(hi, (j+.5)*width)-max(lo, (j-.5)*width)
            if overlap > 0:
                mass[j*width] += p*overlap/(hi-lo)
    return Law(mass)


def compare(exe, training, check, event):
    raw = pack_prior(training, event, 1)
    output = subprocess.run([exe, '--knots'], input=raw, stdout=subprocess.PIPE, check=True).stdout.splitlines()
    cdf = list(map(float, output[0].split()))
    models = {}
    for line in output[1:]:
        minutes, late, change, *q = map(float, line.split())
        key = features(minutes, late, None if isnan(change) else change)
        if isinf(change):
            key = key[:2]
        if key in models:
            raise ValueError('Duplicate row')
        models[key] = quantized(cdf, q, 1 if event == 'arrival' else .5)
    if len(models) != 8*8*6:
        raise ValueError('Missing rows')
    totals = defaultdict(Counter)
    for (minutes, delay, change, extra), count in check.items():
        key = features(minutes, delay, change)
        for arm, k in [('delay', key[:2]), ('trend', key)]:
            s = totals[arm]
            s['n'] += count
            for i, v in enumerate(models[k].score(extra)):
                s[i] += count*v
    return totals


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe', type=Path)
    parser.add_argument('--train', nargs='+', type=Path, required=True)
    parser.add_argument('--check', nargs='+', type=Path, required=True)
    args = parser.parse_args()
    files = [p.stem.partition('-') for p in args.train+args.check]
    if len({k for k, _, _ in files}) != 1 or len({d for _, _, d in files}) != len(files):
        raise ValueError('Use one event and disjoint days')
    event = files[0][0]
    training, check = read(args.train), read(args.check)
    full = evaluate(training, check)
    table = compare(args.exe.resolve(), training, check, event)
    print('event model representation n energy_min coverage% 50/80/90/95')
    for arm in ('delay', 'trend'):
        for label, s in (('histogram', full['all', arm]), ('bank', table[arm])):
            n = s['n']
            print(event, arm, label, n, round(s[0]/n, 5), *(round(100*s[i]/n, 2) for i in range(1, 5)))


if __name__ == '__main__':
    main()
