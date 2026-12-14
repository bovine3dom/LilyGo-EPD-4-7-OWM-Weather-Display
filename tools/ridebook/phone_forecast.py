#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare frozen rail forecasts with independent phone observations on the same train."""
import argparse
from bisect import bisect_left, bisect_right
from collections import defaultdict
import json
from math import isfinite
import os
from pathlib import Path
from statistics import fmean, median
import subprocess
import tempfile

from decode_flight import slots
from phone_gnss import agreement, badge_time_ms as stamp, checkpoints, nearest, project, simultaneous
from phone_link import AssistLog
from replay_flight import ENERGY_ASSETS, ROOT, verify
from utc_windows import excluded, instant, parse_with_windows

HORIZONS = (30, 120, 300, 600, 1200)


def read_fixes(paths, windows, limit):
    fixes = {}
    for path in paths:
        session, link = {}, AssistLog()
        with path.open('rb') as stream:
            for f in checkpoints(stream):
                if f and f['type'].startswith('assist'):
                    link.observe(f)
                if not f or f['type'] != 'fix' or f['mock']:
                    continue
                t = f['utcMs']
                if t > 0 and not excluded(windows, t) and 0 < f.get('accuracyM', 0) <= limit:
                    session[t] = f
        # A reply can follow the fix by many callbacks. Keep the epoch as
        # input, but never score the badge against a position it received.
        for t, f in session.items():
            if link.shared(f):
                f['shared'] = True
            if t not in fixes or not fixes[t].get('shared'):
                fixes[t] = f
    return fixes


def sections(rows, windows):
    """Split on a selection, loss of a bound identity, a time jump or an omitted interval."""
    part = []
    previous = None
    for i, r in enumerate(rows):
        if r and r.kind not in (1, 2, 3, 4, 5, 6, 11, 12, 13):
            continue
        if not r or r.kind in (3, 5, 12, 13) or not r.utc or excluded(windows, stamp(r)):
            if part:
                yield part
            part, previous = [], None
            continue
        if r.kind == 6:
            # The event describes a past call. The badge did not have it
            # until the current device tick.
            if previous and r.line == previous.line and r.boot == previous.boot:
                part.append((i, r))
            continue
        bound = bool(r.flags & 3) and r.run < 65535 and r.date and r.line >= 0
        if previous:
            # A UART fix can have an earlier epoch tick than the radio
            # snapshot just written. Use the signed, wrap-safe difference.
            gap = ((r.ms-previous.ms + (1 << 31)) % (1 << 32)) - (1 << 31)
            if (r.kind == 4 or not bound or (r.boot, r.line, r.run, r.date) !=
                    (previous.boot, previous.line, previous.run, previous.date)
                    or gap < -2000 or abs(stamp(r)-stamp(previous)-gap) > 2000
                    or any(stamp(previous) < end and start <= stamp(r) for start, end in windows)):
                yield part
                part, previous = [], None
        if bound:
            part.append((i, r))
            previous = r
    if part:
        yield part


def sigma(fix):
    # Android horizontal accuracy is the radius of a 68% circle.
    return max(1, round(fix['accuracyM']/1.5096))


def phone_prefix(part, fixes, times):
    # Select identity from the most recent *earlier* report. Use the end
    # of each truncated second to avoid borrowing a later rider input.
    ids = sorted((stamp(r) + (0 if r.kind == 1 else 499), i) for i, r in part if r.kind != 6)
    if not ids:
        return
    first = ids[0][0]
    prev = None
    for t in times[bisect_left(times, first):bisect_right(times, ids[-1][0])]:
        f = fixes[t]
        if (prev is not None and t-prev < 2500) or not 0 <= f.get('speedMps', -1) <= 130:
            continue
        if f.get('speedSigmaMps', 0) > 2:
            continue
        bearing = f.get('bearingDeg', -1)
        if f['speedMps'] > 2 and not 0 <= bearing <= 360:
            continue
        i = ids[bisect_right(ids, (t, float('inf')))-1][1]
        x, y = project(f['lon'], f['lat'])
        v = round(f['speedMps']*10)
        course = round(bearing) % 360 if 0 <= bearing <= 360 else -1
        yield t, f'P {i} {t//1000} {1000+t-first} {round(x)} {round(y)} {v} {course} {sigma(f)}'
        prev = t


def badge_prefix(part):
    previous = None
    for i, r in part:
        if r.kind == 6:
            yield None, f'B {i}'
        elif r.kind == 1 and r.utc != previous and min(r.x_m, r.y_m) > -(1 << 31):
            previous = r.utc
            yield stamp(r), f'B {i}'


def commands(data, fixes, windows, stream, horizons=HORIZONS, *, single=False):
    """Prepare disjoint pairs per horizon. Only earlier sky reports can enter the prediction."""
    times = sorted(fixes)
    targets = [t for t in times if not fixes[t].get("shared")]
    cases = []
    for section, part in enumerate(sections(slots(data), windows)):
        # Use the last millisecond of each truncated UTC second. A
        # report in the same second as a target stays out of that test.
        radio = sorted((stamp(r)+499, i) for i, r in part if r.kind == 2)
        badge = sorted(stamp(r) for _, r in part if r.kind == 1)
        end = max(stamp(r) for _, r in part if r.kind != 6)
        groups = [('badge', badge_prefix(part)), ('phone', phone_prefix(part, fixes, times))]
        if single:
            groups.append(('single', phone_prefix(part, fixes, times)))
        for mode, prefix in groups:
            print('C', file=stream)
            free = {}
            for origin, command in prefix:
                if mode == 'single':
                    # Use the same train, origin and targets. Clear the motion,
                    # stop and traffic history from before this phone reading.
                    print('C', file=stream)
                print(command, file=stream)
                if origin is None:
                    continue
                cursor = bisect_left(radio, (origin+1000,))
                for horizon in sorted(horizons):
                    target = origin + horizon*1000
                    t = nearest(targets, target)
                    if t is None or t > end or abs(t-target) > 750:
                        continue
                    intervening = bisect_left(badge, t)-bisect_right(badge, origin)
                    # A mask starting just before the last real fix must
                    # not consume the entire outage that starts at that fix.
                    group = 'gap' if mode == 'badge' and not intervening else mode
                    if origin < free.get((group, horizon), 0):
                        continue
                    free[group, horizon] = t
                    while cursor < len(radio) and radio[cursor][0] < t:
                        at, i = radio[cursor]
                        print('R', i, at-origin, file=stream)
                        cursor = bisect_left(radio, (at+1,), lo=cursor+1)
                    f = fixes[t]
                    x, y = project(f['lon'], f['lat'])
                    print('Y', t-origin, x, y, sigma(f), file=stream)
                    cases.append(dict(section=section, mode=mode, start=origin, end=t, horizon=horizon,
                                      badge_fixes=intervening, accuracy_m=f['accuracyM']))
    return cases


def score(exe, work, capture, data, fixes, windows, *, single=False):
    """The executable reads original badge slots by index. Never write phone fixes into a ride."""
    with tempfile.TemporaryFile(mode='w+') as stream:
        cases = commands(data, fixes, windows, stream, single=single)
        if not cases:
            return []
        stream.seek(0)
        lines = subprocess.check_output([exe, '--phone', capture], stdin=stream, cwd=work, text=True).splitlines()
    names = lines[0].split()[2:]
    for row, line in zip(cases, lines[1:], strict=True):
        if line == 'unavailable':
            continue
        count, age, *values = line.split()
        numbers = list(map(float, values))
        if len(numbers) != 3*len(names) or not all(isfinite(x) for x in numbers):
            raise ValueError('invalid score from the replay')
        row['reports'] = int(count)
        row['anchor_age_ms'] = int(age)
        row['trials'] = {name: numbers[3*i:3*i+3] for i, name in enumerate(names)}
    return cases


def summarize(cases, start=None, end=None):
    groups = defaultdict(list)
    for row in cases:
        if (start is not None and row['start'] < start) or (end is not None and row['end'] >= end):
            continue
        mode = row['mode']
        if mode == 'badge':
            mode = 'masked' if row['badge_fixes'] else 'gap'
        groups[mode, row['horizon']].append(row)
    result = {}
    for (mode, h), pairs in sorted(groups.items()):
        valid = [p for p in pairs if 'trials' in p]
        g = dict(n=len(valid), unavailable=len(pairs)-len(valid), with_radio=sum(p['reports'] > 0 for p in valid),
                 earlier_anchor=sum(p['anchor_age_ms'] > 0 for p in valid))
        if valid:
            g['trials'] = {}
            for name in valid[0]['trials']:
                es, spread, error = zip(*(p['trials'][name] for p in valid))
                # Several masks can measure the same incident. Also
                # inspect the direction of change per UTC ten minutes.
                blocks = defaultdict(list)
                for p, score_m in zip(valid, es):
                    blocks[p['start']//600000].append(score_m-p['trials']['default'][0])
                g['trials'][name] = dict(energy_m=fmean(es), predictive_spread_m=fmean(spread),
                                         marker_median_m=median(error), marker_mean_m=fmean(error),
                                         blocks=len(blocks), improved_blocks=sum(fmean(b) < 0 for b in blocks.values()))
        result.setdefault(mode, {})[h] = g
    return result


def run(rides, fixes, windows, work, *, single=False):
    cases, raw, boots = [], [], set()
    scorer = work/'flight-energy'
    obj = work/'book.o'
    previous = None
    for idx, ride in enumerate(rides):
        capture = Path(ride['capture']).resolve()
        data = capture.read_bytes()
        blobs = verify(Path(ride['firmware']).read_bytes(), data, Path(ride['assets']), ENERGY_ASSETS)
        present = {r.boot for r in slots(data) if r}
        if boots & present:
            raise ValueError('supply each badge boot once')
        boots |= present
        raw.extend(simultaneous(data, idx, fixes, windows))
        for key, blob in blobs.items():
            (work/key).write_bytes(blob)
        if previous != blobs['book_flash.bin']:
            subprocess.run(['ld', '-r', '-b', 'binary', 'book_flash.bin', '-o', obj], cwd=work, check=True)
            subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-DH752_RAIL_BOOK',
                            '-Itests/atlas_fake', '-Itests/h752_fake', 'tools/ridebook/flight_energy.cpp', obj,
                            '-Wl,-z,noexecstack', '-lz', '-o', scorer], cwd=ROOT, check=True)
            previous = blobs['book_flash.bin']
        checked = work/'checked.ride'
        checked.write_bytes(data)
        for row in score(scorer, work, checked, data, fixes, windows, single=single):
            cases.append(dict(ride=idx, **row))
    return cases, raw


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('manifest', type=Path, help='JSON array of capture, firmware, assets paths')
    parser.add_argument('--phone', type=Path, action='append', required=True)
    parser.add_argument('--max-accuracy-m', type=float, default=25)
    parser.add_argument('--single-phone-fix', action='store_true',
                        help='also score each phone start in isolation on the same dated train')
    parser.add_argument('--pairs', type=Path, help='create private per-window JSON with UTC times')
    parser.add_argument('--score-utc', nargs=2, type=instant, metavar=('START', 'END'), action='append',
                        help='score complete pairs within a block; keep earlier observations as history')
    args = parse_with_windows(parser)
    if any(a >= b for a, b in args.score_utc or ()):
        parser.error('each score window must end after it starts')
    if not 1 <= args.max_accuracy_m <= 60:
        parser.error('specify an accuracy limit of 1 to 60 metres')
    os.umask(0o077)
    fixes = read_fixes(args.phone, args.exclude_utc, args.max_accuracy_m)
    with tempfile.TemporaryDirectory() as work:
        cases, raw = run(json.loads(args.manifest.read_text()), fixes, args.exclude_utc, Path(work),
                         single=args.single_phone_fix)
    if args.pairs:
        with args.pairs.open('x') as out:
            json.dump(cases, out, allow_nan=False)

    def block(a=None, b=None):
        rows = [r for r in raw if a is None or a <= r[1] < b]
        return dict(receiver=agreement(rows), **summarize(cases, a, b))

    result = [block(a, b) for a, b in args.score_utc] if args.score_utc else block()
    print(json.dumps(result, indent=2, allow_nan=False))


if __name__ == '__main__':
    main()
