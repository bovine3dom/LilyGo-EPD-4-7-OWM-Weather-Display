#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare --energy reports. Select a setting on training rides and score it on separate rides."""
import argparse
import json
from math import isfinite, sqrt
from pathlib import Path
from statistics import fmean, stdev


def metrics(rows, candidate):
    default = [r['means']['default']['energy_m'] for r in rows]
    selected = [r['means'][candidate]['energy_m'] for r in rows]
    gains = [a-b for a, b in zip(default, selected)]
    return dict(blocks=len(rows), forecasts=sum(r['n'] for r in rows),
                default_m=fmean(default), selected_m=fmean(selected),
                gain_m=fmean(gains), blocks_improved=sum(g > 0 for g in gains),
                paired_se_m=stdev(gains)/sqrt(len(gains)) if len(gains) > 1 else None)


def fit(training, holdout):
    # A ride supplies one vote at each horizon. A thousand fixes in one
    # carriage share many errors. Keep that whole ride on the same side.
    seen = set()
    keys = None
    for report in training + holdout:
        boots = set(report['boots'])
        if not boots or boots & seen:
            raise ValueError('Use distinct recording boots for each report.')
        seen |= boots
        for group in report['groups'].values():
            if not group['n']:
                continue
            means = group['means']
            if keys is None:
                keys = set(means)
            if set(means) != keys or 'default' not in keys or any(not isfinite(s['energy_m']) for s in means.values()):
                raise ValueError('Use complete reports from the same trial grid.')
    result = {}
    for name in sorted({k for r in training for k in r['groups']}):
        if name == 'provisional_return':
            continue

        def available(reports):
            return [r['groups'][name] for r in reports if r['groups'].get(name, {}).get('n')]

        train = available(training)
        if not train:
            continue
        def loss(k):
            return fmean(r['means'][k]['energy_m'] for r in train)
        chosen = min(keys, key=lambda k: (loss(k), k != 'default', k))
        test = available(holdout)
        result[name] = dict(candidate=chosen, training=metrics(train, chosen),
                            holdout=metrics(test, chosen) if test else None)
    if not result:
        raise ValueError('Supply training rides with at least one bound forecast and return.')
    return result


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--train', nargs='+', required=True, type=Path)
    p.add_argument('--holdout', nargs='+', default=[], type=Path)
    args = p.parse_args()
    try:
        result = fit(*([json.loads(f.read_text()) for f in files] for files in (args.train, args.holdout)))
    except (OSError, ValueError, KeyError, TypeError) as exc:
        p.exit(2, f'{exc}\n')
    print(json.dumps(result, indent=2, allow_nan=False))
