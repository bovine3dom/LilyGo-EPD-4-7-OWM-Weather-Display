#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare graph motion during disjoint masked gaps in a private Sidecar journey."""
import argparse
from collections import Counter, defaultdict
import json
from math import hypot
from pathlib import Path
from statistics import fmean
import subprocess
import tempfile

from phone_forecast import read_fixes
from phone_gnss import nearest, project
from score_cloud import R68, coverage, radial_rank, score
from utc_windows import instant


ROOT = Path(__file__).resolve().parents[2]
HORIZONS = (30, 120, 300, 600)


def gaps(fixes, windows):
    # Hold the receiver off for ten minutes. A withheld position can
    # never become the input to a second gap in this comparison.
    for start, end in windows:
        times = sorted(t for t in fixes if start <= t < end)
        ready = start
        for t in times:
            if t < ready:
                continue
            f = fixes[t]
            speed, angle = f.get('speedMps', -1), f.get('bearingDeg', -1)
            if not (speed >= 0 and 0 <= angle <= 360):
                continue
            ready = t + 1000*max(HORIZONS) + 751
            for horizon in HORIZONS:
                expected = t + horizon*1000
                u = nearest(times, expected)
                if abs(u-expected) > 750:
                    continue
                anchor = (*project(f['lon'], f['lat']), f['accuracyM']/R68, speed, angle, (u-t)/1000)
                yield horizon, anchor, fixes[u]


def read(line, target, matches):
    status, reads, *data = line.split()
    r = dict(status=status, pages=int(reads))
    if status == 'missing':
        return r
    omitted, mx, my, *values = map(float, data)
    points = [(*values[i:i+3], 0) for i in range(0, len(values), 3)]
    if abs(sum(p[2] for p in points)-1) > .00011:
        raise ValueError('incomplete probability distribution')
    x, y = project(target['lon'], target['lat'])
    r.update(radius_m=target['accuracyM'], omitted=omitted,
             radial_rank=radial_rank(points, mx, my, hypot(x-mx, y-my), target['accuracyM']/R68))
    matches.append((r, x, y, points))
    return r


def summary(rows):
    return dict(mean_energy_m=round(fmean(r['energy_m'] for r in rows), 1), coverage_pct=coverage(rows),
                mean_omitted_pct=round(100*fmean(r['omitted'] for r in rows), 2),
                mean_pages=round(fmean(r['pages'] for r in rows), 1))


def compare(cases, track):
    with tempfile.TemporaryDirectory() as work:
        exe = Path(work) / 'corridor'
        subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-DH752_EUROPE',
                        '-Itests/atlas_fake', '-Itests/h752_fake', Path(__file__).resolve().with_suffix('.cpp'),
                        '-o', exe], cwd=ROOT, check=True)
        payload = ''.join(' '.join(map(str, anchor))+'\n' for _, anchor, _ in cases)
        output = subprocess.run([exe, track], input=payload, text=True, stdout=subprocess.PIPE, check=True)
    matches, counts, groups = [], Counter(), defaultdict(list)
    lines = iter(output.stdout.splitlines())
    for horizon, _, ref in cases:
        old, new = (read(next(lines), ref, matches) for _ in range(2))
        label = f"{old['status']}/{new['status']}"
        counts[label] += 1
        if 'missing' not in label:
            groups[horizon, label].append((old, new))
    if next(lines, None) is not None:
        raise ValueError('unexpected forecast count')
    if matches:
        score(matches)
    result = []
    for (seconds, scope), pairs in sorted(groups.items()):
        before, after = zip(*pairs)
        result.append(dict(seconds=seconds, scope=scope, n=len(pairs), cursor=summary(before), fan=summary(after)))
    return dict(counts=counts, paired=result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('edition', type=Path, help='SD root with FIELDATLAS/edition1.json')
    parser.add_argument('--phone', type=Path, action='append', required=True)
    parser.add_argument('--train-utc', nargs=2, type=instant, action='append', required=True, metavar=('START', 'END'))
    args = parser.parse_args()
    windows = sorted(args.train_utc)
    if any(a >= b for a, b in windows) or any(b > c for (_, b), (c, _) in zip(windows, windows[1:])):
        parser.error('specify disjoint train windows with increasing times')
    root = args.edition/'FIELDATLAS'
    layer = json.loads((root/'edition1.json').read_bytes())['edition']['layers']['europe-track']
    key = layer['sha256']
    track = root/'objects'/key[:2]/(key+'.bin')
    if track.stat().st_size != layer['bytes']:
        parser.error('incomplete track object')
    cases = list(gaps(read_fixes(args.phone, (), float('inf')), windows))
    if not cases:
        parser.error('supply a continuous recording with positions in the train windows')
    print(json.dumps(compare(cases, track), indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
