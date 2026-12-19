#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Fit the public-stop component from paired actuals. Score separate service dates."""
import argparse
from bisect import bisect_right
from collections import Counter
import csv
from math import ceil, exp, isfinite
from pathlib import Path

KNOTS = (0, 1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 20, 25, 30)
LEVELS = (.5, .8, .9, .95)


def calls(path):
    """Use one row per visit or a histogram. Times in this file are actual dwell times."""
    data = Counter()
    with Path(path).open(newline='') as stream:
        for row in csv.DictReader(stream):
            seconds = float(row['dwell_s']) if 'dwell_s' in row else 60 * float(row['dwell'])
            n = int(row.get('count', 1))
            if not isfinite(seconds) or seconds < 0 or n <= 0:
                raise ValueError(f'Check the dwell and count in {path}')
            data[seconds] += n
    return data


def exposure(data, elapsed):
    # A stop of duration d can contain both observations at d-elapsed
    # seconds of possible starting times. Short stops still count as calls.
    return sum(max(0, d-elapsed)*n for d, n in data.items())


def fit(data):
    total = exposure(data, 0)
    if not total:
        raise ValueError('Need positive dwell time')
    knots = tuple(round(exposure(data, 60*m)/total, 5) for m in KNOTS)
    if not knots[-2] > knots[-1] > 0:
        raise ValueError('Need more observations in the long-stop tail')
    return knots


def public_stop(knots, seconds):
    """Use the same rounded knots, linear segments and long tail as the badge."""
    t = seconds / 60
    i = bisect_right(KNOTS, t)
    if i == len(KNOTS):
        scale = 2*knots[-1]*(KNOTS[-1]-KNOTS[-2])/(knots[-2]-knots[-1])
        return knots[-1]/(1 + (t-KNOTS[-1])/scale)**2
    return knots[i-1] + (knots[i]-knots[i-1])*(t-KNOTS[i-1])/(KNOTS[i]-KNOTS[i-1])


def quantile(survival, p):
    lo, hi = 0., 60.
    while survival(hi) > 1-p:
        hi *= 2
    for _ in range(45):
        mid = (lo+hi)/2
        if survival(mid) > 1-p:
            lo = mid
        else:
            hi = mid
    return hi


def evaluate(data, knots, seen):
    """Expected time CRPS (seconds) and central interval coverage at a random observation."""
    total = exposure(data, seen)
    if not total:
        raise ValueError(f'No observed spans of {seen} s')
    base = public_stop(knots, seen)
    def truth(t):
        return exposure(data, seen+t)/total
    def trial(t):
        return public_stop(knots, seen+t)/base
    def slow(t):
        return exp(-t/300)
    def first(t):
        return public_stop(knots, t)

    horizon = int(ceil(max(60*KNOTS[-1], max(data)-seen)))
    # One-second midpoint quadrature, followed by the exact integral of
    # squared survival beyond the longest held-out wait and the last knot.
    remaining = [truth(i+.5) for i in range(horizon)]
    scale = 120*knots[-1]*(KNOTS[-1]-KNOTS[-2])/(knots[-2]-knots[-1])
    tail = scale+horizon-60*KNOTS[-1]
    # The first-observation control isolates the effect of knowing how
    # long the train has been stationary, with identical fitted knots.
    for name, predict, integral in [('exp', slow, 150), ('public', trial, (tail+seen)/3), ('first', first, tail/3)]:
        score = 0.
        for i, real in enumerate(remaining):
            pred = predict(i+.5)
            score += real*(1-pred)**2 + (1-real)*pred**2
        score += integral*predict(horizon)**2
        coverage = []
        for level in LEVELS:
            lo, hi = (1-level)/2, (1+level)/2
            coverage.append(100*(truth(quantile(predict, lo))-truth(quantile(predict, hi))))
        yield name, score, coverage


def main(args):
    groups = []
    used = set()
    for part in (args.fit, args.check):
        data = Counter()
        for source in part:
            archive = args.darwin and Path(source).suffix.lower() != '.csv'
            key = source if archive else Path(source).resolve()
            if key in used:
                raise ValueError('Use each source once')
            used.add(key)
            if archive:
                from dwell_delays import darwin
                data.update(60*r[2] for r in darwin(args.darwin, source))
            else:
                data.update(calls(source))
        groups.append(data)
        print('Calls', sum(data.values()), 'zero duration', data[0], 'seconds', exposure(data, 0))
    train, check = groups
    if not exposure(check, 0):
        raise ValueError('Need positive dwell time in validation data')
    knots = fit(train)
    print('Knot minutes', *KNOTS)
    print('Survival', *(f'{s:.5f}' for s in knots))
    print('observed_s exposure_min actual_wait_120% model time_CRPS_s coverage% 50/80/90/95')
    for seen in (0, 60, 120, 300, 600):
        total = exposure(check, seen)
        if not total:
            print(seen, 'no exposure')
            continue
        for name, score, cov in evaluate(check, knots, seen):
            print(seen, round(total/60, 1), round(100*exposure(check, seen+120)/total, 2),
                  name, round(score, 2), *(round(c, 2) for c in cov))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--darwin', type=Path, help='Accept archive dates alongside CSV paths')
    parser.add_argument('--fit', nargs='+', required=True)
    parser.add_argument('--check', nargs='+', required=True)
    main(parser.parse_args())
