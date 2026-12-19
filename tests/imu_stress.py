#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Stress the turn likelihood with drift and ordinary phone movements."""
import argparse
from math import isfinite
import sys


def perturb(lines, bias=0., yaw=0., tilt=0., period=60):
    """Disturb the full sensor recording once, before any cutoffs are selected."""
    if period < 5 or not all(map(isfinite, (bias, yaw, tilt))) or tilt < 0:
        raise ValueError('Check the rotation parameters')
    it = iter(lines)
    header = next(it, '').split()
    if len(header) != 6 or header[0] != 'I' or header[2] not in ('K', 'J'):
        raise ValueError('Supply synthetic turn intervals from --gap-stride --course-proxy')
    yield ' '.join(header)
    # Anchor the phone movement to the first leg clock. A missed window
    # supplies zero evidence. It must not move the disturbance to a later turn.
    start = None
    for line in it:
        if start is None:
            start = int(line.split()[0])
        if not line.startswith('K '):
            yield line.rstrip()
            continue
        tag, a, b, ready, angle, transverse, accel, gap, error = line.split()
        lo, hi = int(a), int(b)
        if not lo < hi <= int(ready):
            raise ValueError('Invalid synthetic sample clock')
        # A three-second rotation every period, alternating direction.
        # Integrate only the part that overlaps an available measurement.
        ms = period * 1000
        left = (lo-start)//ms
        angle = float(angle) + bias*(hi-lo)/1000
        transverse = float(transverse)
        for i in range(left, (hi-start)//ms + 1):
            t = start+i*ms+1000
            f = max(0, min(hi, t+3000)-max(lo, t))/3000
            angle += (-yaw if i % 2 else yaw)*f
            transverse += tilt*f
        yield ' '.join((tag, a, b, ready, str(angle), str(transverse), accel, gap, error))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bias', type=float, default=0, help='Additional constant yaw rate in degrees/s')
    parser.add_argument('--yaw', type=float, default=0, help='Degrees turned about the vertical')
    parser.add_argument('--tilt', type=float, default=0, help='Degrees turned about a horizontal axis')
    parser.add_argument('--period', type=int, default=60, help='Seconds between movements')
    for row in perturb(sys.stdin, **vars(parser.parse_args())):
        print(row)
