#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Send batched scores through Sidecar and the badge decoder. Keep all recorded GPS opportunities fixed."""
import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
from itertools import cycle
from pathlib import Path
from statistics import median
import subprocess
import tempfile
import zlib

from check_phone_orbits import ROOT, encoder, rolling_wire
from decode_flight import ROW, slots


def blocks(path):
    previous = stamp = None
    for line in path.read_text().splitlines():
        _, kind, score, ready, start, end, *_ = line.split()
        ready, start, end = map(int, (ready, start, end))
        if kind != 'S' or end > ready or end <= start:
            raise ValueError('Use accelerometer blocks from fusion_lab.py motion --rolling')
        # A new phone clock sample can shift the badge endpoint by a few ms.
        # Recover the fixed three-second step on the source clock.
        stamp = stamp+3000 if previous == start else end
        previous = end
        yield ready, end, stamp, float(score)


def schedule(rows, samples, interval, counts):
    """Use recorded timed-route availability. Reserve 20 s before each real request."""
    if not samples or interval < 0:
        raise ValueError('Check the scores and request interval')
    first, last = samples[0][0], samples[-1][0]
    windows = [r for r in rows if r.kind == 36 and first <= r.ms <= last and r.flags in (2, 3)]
    delays = [r.measured_chain_or_unused_m for r in windows if r.flags == 3 and not r.quality]
    forecasts = [r for r in rows if r.kind == 24 and first <= r.ms <= last]
    if not delays or not forecasts or any(r.kind == 37 for r in rows):
        raise ValueError('Use one intact boot with recorded cache checks and original motion-free forecasts')
    times = [r.ms for r in forecasts]
    delays = cycle(delays)
    boot = rows[0].boot
    index = nonce = 0
    armed = retry = False
    since = first

    def contact(kind, read, closed, ident):
        nonlocal index, armed, retry, since
        group = []
        while index < len(samples) and samples[index][0] <= read:
            _, end, stamp, score = samples[index]
            group.append((stamp, score))
            index += 1
        since, retry = closed, False
        armed = bool(group) and closed-end < 60000
        counts['extra' if kind == 4 else 'ordinary'] += 1
        # Allow 100 ms for the write. Record at the end of the contact.
        return boot, ident, kind, read+stamp-end if group else read, min(closed, read+100), closed, 6, group

    for window in [*windows, None]:
        start = window.ms-window.age_ms if window else last
        now = since
        while armed and interval:
            now += 2000
            if now+20000 >= start:
                break
            i = bisect_right(times, now)-1
            if now-since >= 600000:
                break
            if i < 0 or now-since < interval*(2 if retry else 1):
                continue
            f = forecasts[i]
            if f.line <= 0 or f.flags & 32 or now-f.ms > 30000 or now-f.ms+f.age_ms < 15000:
                continue
            read = now+next(delays)
            nonce += 1
            counts['extra_radio_ms'] += read+1000-now
            yield contact(4, read, read+1000, nonce)
            now = since
        if window:
            if window.quality:
                armed, retry, since = armed and not retry, True, window.ms
                counts['failed_ordinary'] += 1
            else:
                yield contact(window.flags, start+window.measured_chain_or_unused_m, window.ms, window.receiver_tod_ms)


def simulate(ride, scores, refs, output, interval):
    raw = ride.read_bytes()
    rows = list(slots(raw))
    if not rows or not all(r and r.boot == rows[0].boot for r in rows):
        raise ValueError('Use one intact boot')
    samples, counts = list(blocks(scores)), Counter()
    contacts = list(schedule(rows, samples, interval*1000, counts))
    with tempfile.TemporaryDirectory() as work:
        reader = Path(work)/'probe'
        subprocess.run(['g++', '-std=c++17', '-O2', str(ROOT/'tests/test_phone_orbits.cpp'), '-o', reader], check=True)
        wire = rolling_wire(encoder(work), reader, contacts)
    additions = defaultdict(list)
    ages = []
    for r in slots(wire):
        assert r and r.candidates == (1 << r.listed)-1
        # Clear the transport test mask. Only the estimator can score an input.
        row = r._replace(candidates=0)
        content = ROW.pack(*row)[:76]
        additions[row.ms].append(content+zlib.crc32(content).to_bytes(4, 'little'))
        ages.extend(row.age_ms + i*3000 for i in range(row.listed))
    if not ages:
        raise ValueError('No paired rolling packets')
    counts.update(blocks=len(samples), packets=len(wire)//80, transmitted=len(ages), median_age_ms=median(ages),
                  max_age_ms=max(ages))
    targets = {int(i): rest for i, rest in (line.split(' ', 1) for line in refs.read_text().splitlines())}
    pending = sorted(additions, reverse=True)
    output.mkdir(mode=0o700)
    with (output/'wire.ride').open('xb') as dst, (output/'wire.refs').open('x') as labels:
        for i, r in enumerate(rows):
            # As in motion_rows(), release all arrived packets before the next forecast.
            if r.kind == 24:
                while pending and pending[-1] <= r.ms:
                    dst.writelines(additions[pending.pop()])
            if i in targets:
                assert r.kind == 24
                print(dst.tell()//80, targets.pop(i), file=labels)
            dst.write(raw[80*i:80*i+80])
    assert not targets
    print(dict(counts), 'after_last_forecast', len(pending))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('ride', 'scores', 'refs', 'output'):
        parser.add_argument(name, type=Path)
    parser.add_argument('--interval', type=int, default=120, help='Seconds between motion windows. Use 0 for ordinary contacts only.')
    args = parser.parse_args()
    if args.interval < 0:
        parser.error('Use a positive interval or 0')
    simulate(**vars(args))
