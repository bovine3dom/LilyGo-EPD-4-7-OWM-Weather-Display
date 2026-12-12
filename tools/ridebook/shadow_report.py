#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare terrain calls with satellite signal levels. Print anonymous totals for one local ride."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
from decode_flight import ROW, slots
from flight_report import stats

SOURCES = ('no_site', 'recent_fix', 'estimate', 'receiver_reference')
CONTROLS = ('centre', 'vs_minus_2km', 'vs_plus_2km', 'vs_rotated')


def unpack(r):
    # FlightRow type 15, version 1. Each control counts the SAME satellite at the two sites.
    if r.sigma_m != 1 or r.flags not in (0, 1, 2, 3, 5, 6, 7):
        raise ValueError('unknown shadow format')
    if not (r.systems <= r.listed <= min(r.view, 64) and r.view <= 128 and
            0 <= r.quality <= 64 and 0 <= r.station <= r.date and
            all(0 <= n <= 72 for n in (r.signals, r.good_signals, r.sats_used))):
        raise ValueError('invalid shadow sample')
    if r.flags & 4 and (r.line < 0 or r.measured_chain_or_unused_m < 0):
        raise ValueError('missing surface reference')
    data = ROW.pack(*r)
    counts = [data[i:i+6] for i in range(40, 64, 6)]
    for rays, row in zip((r.signals, r.good_signals, r.sats_used, r.signals), counts):
        clear, strong, blank, blocked, other, silent = row
        if (clear+blocked > r.listed or (not rays and clear+blocked) or
                strong+blank > clear or other+silent > blocked or
                any(a > b for a, b in zip(row, counts[0]))):
            raise ValueError('inconsistent shadow counts')
    return counts


def levels(total, strong, blank):
    return dict(n=total, at_least_25=strong, blank_or_zero=blank, weak=total-strong-blank,
                strong_pct=round(100*strong/total, 2) if total else None)


def contrast(rows):
    # The first column always describes the centre. On a paired row, the alternative says the reverse.
    c, s, z, b, t, u = map(sum, zip(*rows))
    return dict(epochs=sum(bool(a[0]+a[3]) for a in rows), clear=levels(c, s, z), blocked=levels(b, t, u))


def report(blob):
    damaged = invalid = total = 0
    groups = defaultdict(list)
    work, peak, tiles = [], [], []
    for r in slots(blob):
        if r is None:
            damaged += 1
            continue
        if r.kind != 15:
            continue
        try:
            calls = unpack(r)
        except ValueError:
            invalid += 1
            continue
        total += 1
        key = SOURCES[r.flags & 3]
        if r.flags:
            key += '/surface' if r.flags & 4 else '/unchecked'
        key += '/includes_forecast' if r.systems else '/reported'
        groups[key].append((r, calls))
        if r.quality:
            tiles.append(r.quality)
            work.append(r.date)
            peak.append(r.station)
    summaries = {}
    for key, items in groups.items():
        rows, calls = zip(*items)
        summaries[key] = dict(epochs=len(items), satellites=sum(r.view for r in rows),
                              bearings=sum(r.listed for r in rows), forecasts=sum(r.systems for r in rows),
                              complete_skylines=sum(r.signals == 72 for r in rows),
                              **{k: contrast(v) for k, v in zip(CONTROLS, zip(*calls))})
    return dict(epochs=total, damaged_ride_rows=damaged, invalid_shadow_rows=invalid, tiles=stats(tiles),
                work_us=stats(work), peak_step_us=stats(peak), worst_step_us=max(peak, default=None), groups=summaries)


if __name__ == '__main__':
    from acquisition import load
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path, help='local .ride file or one session folder inside FIELDLOG')
    print(json.dumps(report(load(parser.parse_args().capture)), indent=2))
