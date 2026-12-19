#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare field replay budgets. Fix the strata before looking at a larger model."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
from math import isfinite
from pathlib import Path
from statistics import fmean

from fusion_lab import group, metrics


@dataclass(frozen=True)
class Support:
    variant: int
    manual: int
    generation: int
    proposals: int
    clocks: int
    dated: int
    paths: int
    omitted: float
    graph: float
    area: float

    def source(self):
        if self.area > .5:
            return 'area'
        if self.graph > .5:
            return 'graph'
        return 'pinned' if self.manual else 'dated'


def samples(lines):
    seen, pending, variant = set(), None, None
    for line in lines:
        f = line.split()
        if not f:
            continue
        if f[0] == 'Support':
            if pending or len(f) != 13:
                raise ValueError('Unpaired support')
            key = tuple(map(int, f[1:3]))
            info = Support(*map(int, f[3:10]), *map(float, f[10:]))
            if variant not in (None, info.variant):
                raise ValueError('Mixed budgets')
            variant = info.variant
            pending = key, info
        if f[0] == 'Recorded':
            if not pending or f[1] != 'all' or pending[0] != tuple(map(int, f[2:4])) or pending[0] in seen:
                raise ValueError('Missing or repeated target')
            key, info = pending
            pending = None
            seen.add(key)
            if f[5] == 'missing':
                yield key, int(f[4]), 'missing', info, None
                continue
            if f[5] not in ('0', '1') or not info.paths:
                raise ValueError('Invalid projection')
            score, rank = map(float, f[6:8])
            if not isfinite(score) or not 0 <= rank <= 1.00001:
                raise ValueError('Invalid score')
            yield key, int(f[4]), ('complete', 'partial')[int(f[5])], info, (score, rank)
    if pending or not seen:
        raise ValueError('Incomplete run')


def compare(control, test, groups, counts):
    a, b = list(samples(control)), list(samples(test))
    if len(a) != len(b):
        raise ValueError('Unpaired targets')
    for (key, age, status, p, left), (other, second, result, q, right) in zip(a, b):
        if (key, age, p.manual) != (other, second, q.manual):
            raise ValueError('Different target, anchor age or selection')
        counts[status, result] += 1
        if left is None or right is None:
            continue
        tags = ('all', p.source(), 'leg-' + str(key[0]), 'lost' if p.omitted > .0001 else 'retained',
                'expanded' if q.clocks > p.clocks else 'other', 'reloaded' if q.generation != p.generation else 'same-gen')
        for tag in tags:
            for span in ('all', group(age)):
                groups[status, span, tag].append((left, right, p.omitted, q.omitted, p.clocks, q.clocks))


def report(pairs):
    groups, counts = defaultdict(list), Counter()
    for control, test in pairs:
        with control.open(encoding='latin-1') as a, test.open(encoding='latin-1') as b:
            compare(a, b, groups, counts)
    print('Transitions', dict(counts))
    print('control age support n | mean ES m coverage 50/80/90/95 | comparison | omitted fractions | clocks')
    for key, rows in sorted(groups.items()):
        a, b, *info = zip(*rows)
        print(*key, len(a), *(tuple(round(x, 2) for x in metrics(side)) for side in (a, b)),
              *(round(fmean(values), 5) for values in info))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--pair', type=Path, nargs=2, action='append', required=True)
    report(p.parse_args().pair)
