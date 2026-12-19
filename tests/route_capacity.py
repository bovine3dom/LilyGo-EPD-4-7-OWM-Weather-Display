#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare service prefixes on identical targets, including the cost of the missing ones."""
import argparse
from collections import Counter, defaultdict
from math import ceil, isfinite
from pathlib import Path
from statistics import fmean

from fusion_lab import group, metrics


def widths(weights):
    # Effective sample size of the proposal. This decision knows only
    # search scores, before a route read, reference, or future fix.
    n = len(weights)
    effective = sum(weights)**2 / sum(w*w for w in weights)
    return {**{str(k): min(k, n) for k in range(2, 7)},
            'adaptive': min(n, max(2, ceil(effective)))}


def compare(streams):
    cost, scores, counts = defaultdict(list), defaultdict(list), Counter()
    for lines in streams:
        launched, seen = {}, set()
        legs = finished = None
        for line in lines:
            fields = line.split()
            if not fields:
                continue
            tag, *items = fields
            if finished is not None:
                raise ValueError('Rows after footer')
            if tag == 'Capacity':
                if legs is not None or len(items) != 3 or items[0] != '6':
                    raise ValueError('Bad capacity header')
                legs = int(items[2])
            elif tag == 'Finished':
                finished = int(items[0])
            elif tag == 'Bytes':
                continue
            elif tag == 'NoCourse':
                counts['no_course_starts'] += 1
            elif tag == 'Open':
                leg, cut, n, search = map(int, items[:4])
                if not legs or not 0 <= leg < legs or (leg, cut) in launched or not 0 <= n <= 6:
                    raise ValueError('Invalid launch')
                if len(items) != 5+(2*n if n >= 3 else 0):
                    raise ValueError('Missing service costs')
                policy = {}
                if n >= 3:
                    weights, reads = list(map(float, items[5::2])), list(map(int, items[6::2]))
                    if not all(0 < w <= 1 for w in weights) or min(search, *reads) < 0:
                        raise ValueError('Invalid weight or cost')
                    policy = widths(weights)
                    if policy['adaptive'] != int(items[4]):
                        raise ValueError('Badge and host budgets differ')
                    for name, k in policy.items():
                        cost[name].append((k, search, sum(reads[:2]), sum(reads[2:k]), sum(weights[k:])/sum(weights)))
                launched[leg, cut] = n, policy
            elif tag == 'Beam':
                leg, cut, badge, utc, age = map(int, items[:5])
                source = 'badge' if badge else 'phone'
                key = (leg, cut, badge, utc)
                if (leg, cut) not in launched or key in seen or badge not in (0, 1) or not utc-age <= cut < utc:
                    raise ValueError('Bad target')
                seen.add(key)
                n, policy = launched[leg, cut]
                if n < 3:
                    if items[5:] != ['narrow']:
                        raise ValueError('Bad narrow row')
                    counts[source+'_narrow'] += 1
                    continue
                results = items[5:]
                if len(results) % 3 or len(results) > 3*(n-1):
                    raise ValueError('Bad score row')
                parsed = {}
                for i in range(0, len(results), 3):
                    flag = results[i]
                    energy, rank = map(float, results[i+1:i+3])
                    if flag not in ('0', '1') or not (isfinite(energy) and energy >= 0 and 0 <= rank <= 1.00001):
                        raise ValueError('Invalid score')
                    parsed[2+i//3] = flag == '1', (energy, rank)
                for name, k in policy.items():
                    if k not in parsed:
                        counts[f'{source}_missing_{name}'] += 1
                if n not in parsed:
                    counts[source+'_unpaired'] += 1
                    continue
                # Use the same capacity scope for every prefix. Explicit
                # truncation within six is reported separately from this.
                scope = 'partial' if parsed[n][0] else 'complete'
                for name, k in policy.items():
                    if k < n:
                        counts[f'{source}_limited_{name}'] += 1
                    for bucket in ('all', group(age)):
                        scores[source, scope, bucket, name].append(parsed[k][1])
            else:
                raise ValueError('Unknown capacity row')
        if not legs or finished != legs:
            raise ValueError('Incomplete run')
    return cost, scores, counts


def report(streams):
    cost, scores, counts = compare(streams)
    print('Counts', dict(counts))
    print('width starts mean_width search_B first_two_B extra_B omitted_mass')
    for name, rows in sorted(cost.items()):
        print(name, len(rows), *(round(fmean(x), 4) for x in zip(*rows)))
    print('receiver scope fix_age width pairs energy_m coverage% 50/80/90/95')
    for key, values in sorted(scores.items()):
        print(*key, len(values), *(round(x, 2) for x in metrics(values)))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path, nargs='+')
    report([path.read_text().splitlines() for path in parser.parse_args().inputs])
