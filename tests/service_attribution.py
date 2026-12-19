#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Join a rider diary to completed automatic replays. Keep labels out of the estimator."""
import argparse
from collections import defaultdict
from math import isfinite
from pathlib import Path
from statistics import fmean

from fusion_lab import group, metrics


def choices(lines):
    header = next(lines).split()
    if len(header) != 4 or header[0] != 'P':
        raise ValueError('Use the P header and dated service rows from --pinned-offset')
    for _ in range(int(header[-1])):
        start, stop, table, run, day = map(int, next(lines).split()[:5])
        if start >= stop or not (0 <= table < 32 and 0 <= run < 1 << 26 and day > 0):
            raise ValueError('Supply a known dated service for each window')
        yield start, stop, (table << 26 | run, day)


def outcomes(lines, diary, aliases=()):
    pools, offers, rows = {}, defaultdict(set), {}
    for line in lines:
        f = line.split()
        if not f:
            continue
        if f[0] == 'Proposal':
            leg, query, role, run, day = map(int, f[1:])
            offers[leg, query, role].add((run, day))
        elif f[0] == 'Pool':
            leg, query, status, count, overflow = map(int, f[1:])
            pools[leg, query] = status, count, overflow
        elif f[0] == 'Roster':
            leg, utc, query, clocks, page = map(int, f[1:])
            if (leg, utc) in rows or not 0 <= leg < len(diary):
                raise ValueError('Repeated forecast or missing diary entry')
            rows[leg, utc] = query, clocks, page, {}
        elif f[0] == 'Component':
            leg, utc, run, day = map(int, f[1:5])
            components = rows[leg, utc][-1]
            mass, score, rank = map(float, f[5:])
            if ((run, day) in components or not 0 < mass <= 1.0001 or
                    not isfinite(score) or not 0 <= rank <= 1.0001):
                raise ValueError('Invalid dated component')
            components[run, day] = mass, score, rank
        elif f[0] == 'Recorded':
            if f[1] != 'all':
                raise ValueError('Use --field-bank')
            leg, utc, age = map(int, f[2:5])
            query, clocks, page, components = rows.pop((leg, utc))
            if len(components) > clocks or sum(x[0] for x in components.values()) > 1.0001:
                raise ValueError('Clock mass exceeds the forecast')
            start, stop, service = diary[leg]
            if not start <= utc < stop:
                continue
            if f[5] == 'missing':
                scope, full = 'missing', None
            elif f[5] in ('0', '1'):
                scope = 'partial' if int(f[5]) else 'complete'
                full = tuple(map(float, f[6:8]))
            else:
                raise ValueError('Invalid full forecast')
            keys = {service} | {(run, day) for index, run, day in aliases if index == leg}
            represented = keys.intersection(components)
            if len(represented) > 1:
                raise ValueError('Two resident aliases need a joint spatial score')
            component = components[represented.pop()] if represented else None
            if component:
                mass = component[0]
                cause = 'below-10%' if mass < .1 else '10-50%' if mass < .5 else '50-90%' if mass < .9 else '90%+'
            elif not query:
                cause = 'before-search'
            elif (leg, query) not in pools:
                raise ValueError('Missing search audit')
            elif keys & offers[leg, query, 2]:
                cause = 'ranked-no-law'
            elif keys & (offers[leg, query, 1] | offers[leg, query, 3]):
                cause = 'proposed-unranked'
            elif pools[leg, query][0] > 1:
                cause = 'read-error'
            elif pools[leg, query][2]:
                cause = 'outside-retained-pool'
            else:
                cause = 'absent'
            yield scope, cause, age, full, component
    if rows:
        raise ValueError('Missing full forecast')


def summary(diary, paths, aliases=()):
    buckets = defaultdict(list)
    for path in paths:
        with path.open(encoding='latin-1') as stream:
            for scope, cause, age, full, component in outcomes(stream, diary, aliases):
                for key in ('all', group(age)):
                    for label in (cause, 'any'):
                        buckets[scope, key, label].append((full, component))
    if not buckets:
        raise ValueError('Empty diary overlap')
    print('scope age service n mean_mass full_ES_m coverage_50/80/90/95 conditional_n conditional_ES_m coverage_50/80/90/95')
    for k, entries in sorted(buckets.items()):
        mass = fmean(c[0] if c else 0 for _, c in entries)
        def fmt(values):
            return ' '.join(f'{v:.2f}' for v in metrics(values)) if values else '-'
        conditional = [c[1:] for _, c in entries if c]
        print(*k, len(entries), round(mass, 4), fmt([f for f, _ in entries if f]), len(conditional), fmt(conditional))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('diary', type=Path)
    parser.add_argument('replay', type=Path, nargs='+')
    parser.add_argument('--alias', nargs=3, metavar=('LEG', 'PACKED_RUN', 'DAY'), type=int, action='append', default=[])
    args = parser.parse_args()
    with args.diary.open() as stream:
        summary(list(choices(stream)), args.replay, args.alias)
