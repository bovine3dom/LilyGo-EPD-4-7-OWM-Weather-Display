#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Prepare paired short accelerometer trials. Keep the three input sources separate."""
import argparse
import math
from pathlib import Path
import random
import sys

from assist_timing import MotionInputs, replay_rows


def proxy(lines, rng):
    """Use two disjoint Doppler epochs per five seconds as synthetic sensor input.

    Reserve the same two slots in every arm, even if a speed is absent. Leave
    the 15 s reference slot alone. A phone without a fix cannot supply this
    proxy; the measured trial can still use its accelerometer.
    """
    pairs = {}
    for line in lines:
        f = line.split()
        if f[:1] == ['B']:
            yield line
            continue
        if len(f) != 8 or f[0] != 'P':
            raise ValueError('Use raw automatic inputs without other motion trials')
        utc, receipt = map(int, f[1:3])
        block, phase = divmod(utc, 5000)
        slot = phase//1000
        if slot not in (1, 4):
            yield line
            continue
        assert utc % 15000 >= 1000
        speed = float(f[6])
        if speed >= 0 and math.isfinite(speed):
            pairs.setdefault(block, {}).setdefault(slot, (utc, receipt, speed))
    for _, pair in sorted(pairs.items()):
        if len(pair) != 2:
            continue
        a, t, u = pair[1]
        b, s, v = pair[4]
        # A stress test, not a sensor calibration. The generator uses a
        # continuous speed response, variable coupling, broad multiplicative
        # noise and handling that can masquerade as vehicle motion.
        moving = math.tanh((u+v)/8)
        handling = rng.random() < .25
        rough = rng.lognormvariate(0, .85)
        vibration = rough*(.014+.052*moving)
        horizontal = abs(.45*(v-u)*1000/(b-a)+rng.gauss(0, .075))
        tilt = rng.expovariate(1)
        if handling:
            tilt += rng.expovariate(1/24)
            vibration += rng.expovariate(1/.4)
            horizontal += rng.expovariate(1/.25)
        rms = math.hypot(vibration, horizontal)
        yield f'D {a} {b} {max(t,s,b)} 0 {tilt} {rms} .04 {vibration} {horizontal}\n'


def measured(lines, path, windows):
    for line in lines:
        if line.split()[:1] not in (['P'], ['B']):
            raise ValueError('Use raw automatic inputs without other motion trials')
        yield line
    data = MotionInputs()
    with path.open('rb') as f:
        for row in replay_rows(f):
            data.observe(row)
    for row in data.turns(windows, dynamics=True):
        yield 'D ' + ' '.join(map(str, row)) + '\n'


def prepare(lines, phone=None, seed=1220):
    header = next(lines)
    f = header.split()
    if len(f) != 4 or f[0] != 'A' or int(f[-1]) <= 0:
        raise ValueError('Use assist_timing.py extract --automatic')
    yield 'D ' + header
    windows = []
    for _ in range(int(f[-1])):
        line = next(lines)
        start, stop = map(int, line.split()[:2])
        if start >= stop or windows and start < windows[-1][1]:
            raise ValueError('Check the leg windows')
        windows.append((start, stop))
        yield line
    count = 0
    rows = measured(lines, phone, windows) if phone else proxy(lines, random.Random(seed))
    for row in rows:
        if row.startswith('D '):
            a, b, ready = map(int, row.split()[1:4])
            if not any(start <= a < b <= ready < stop for start, stop in windows):
                continue
            count += 1
        yield row
    if not count:
        raise ValueError('No paired acceleration samples')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    source = p.add_mutually_exclusive_group(required=True)
    source.add_argument('--synthetic', action='store_true')
    source.add_argument('--phone', type=Path, help='Use the same continuous recording as the input file')
    p.add_argument('--seed', type=int, default=1220)
    args = p.parse_args()
    sys.stdout.writelines(prepare(sys.stdin, args.phone, args.seed))
