#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Estimate opportunities for short phone GNSS requests in paired ride logs.

The original phone ran continuously. Mask its callbacks to compare schedules;
measure real receiver start times and power separately on a phone.
"""
import argparse
from bisect import bisect_left, bisect_right
from dataclasses import dataclass
import json
from pathlib import Path
import zlib

from decode_flight import slots
from flight_report import adjacent, stats
from phone_gnss import WEEK_NS, badge_sessions, checkpoints, epoch_time, gps_l1
from phone_lnav import Broadcasts
from utc_windows import instant


@dataclass(frozen=True)
class Request:
    at: int  # UTC ms, from a badge observation
    since: int  # start of the current badge outage
    end: int


def plan(data, start, end, *, spacing_s=600, duration_s=15):
    """Use only the badge history up to each request. Preserve the budget across reboots."""
    previous = first = None
    gaps, measured, candidates = set(), set(), []
    for r in slots(data):
        if r is None or r.kind in (1, 3, 5, 12, 13):
            previous = None
        if r is None or r.kind not in (1, 2):
            continue
        t = r.utc * 1000 + 500  # radio snapshots have whole-second resolution
        if not r.utc or not start <= t < end:
            previous = None
            continue
        if r.kind == 1 or r.quality != 0:
            measured.add(r.utc)
            previous = None
            continue
        if adjacent(previous, r, 16000) and previous.utc <= r.utc:
            gaps.update(range(previous.utc + 1, r.utc))
        else:
            first = t
        previous = r
        # Ask early when the train has a broad distribution or no visible marker.
        if t-first >= 60000 and (not (r.flags & 32) or r.spread_m >= 300 or t-first >= 600000):
            candidates.append((t, first))
    requests = []
    for t, first in sorted(candidates):
        if requests and t-requests[-1].at < spacing_s*1000:
            continue
        if t + duration_s*1000 <= end:
            requests.append(Request(t, first, t + duration_s*1000))
    return gaps - measured, requests


def has_pair(signals, week, nav):
    count = 0
    for m in signals:  # gps_l1 has already deduplicated the satellites
        if any(e.valid(week, m['txNs']/1e9) for e in nav.orbits.get(m['sv'], ())):
            count += 1
            if count == 2:
                return True
    return False


def replay(rows, gaps, requests, start, end):
    """Use receipt order for orbit availability and the observation epoch for positions."""
    always, sparse = Broadcasts(), Broadcasts()
    fixes, candidates, geometry, seen = [], set(), set(), set()
    pairs = {r: set() for r in requests}
    times = [r.at for r in requests]
    last = -1
    clock_errors = 0
    for row in rows:
        if not row or row['type'] not in ('nav', 'raw', 'fix'):
            continue
        now = row['wallMs']
        if not start <= now < end:
            continue
        if row['bootNs'] < last:
            raise ValueError('supply one time-ordered phone recording')
        last = row['bootNs']
        i = bisect_right(times, now)-1
        req = requests[i] if i >= 0 and now < requests[i].end else None
        if row['type'] == 'nav':
            if row['messageType'] == 0x101:
                always.receive(row)
                # A GPS L1 subframe lasts six seconds. Exclude a partial first one.
                if req and now >= req.at+6000:
                    sparse.receive(row)
            continue
        if row['type'] == 'fix':
            if row['mock'] or not 0 < row.get('accuracyM', 0) <= 1000:
                continue
            t = row['utcMs']
            if not start <= t < end:
                continue
            if abs(now-t-(row['bootNs']-row['elapsedNs'])/1e6) > 2000:
                clock_errors += 1
                continue
            fixes.append((t, max(now, t), row['accuracyM']))
            continue
        clock = row['clock']
        key = clock['discontinuities'], clock['timeNs']
        if key in seen or not row['signals']:
            continue
        seen.add(key)
        t, _ = epoch_time(clock, None, None)
        if t is None or not start <= t < end or abs(now-t) > 5000:
            continue
        signals = [s for s in gps_l1(row) if s.get('code') == 'C']
        if len(signals) < 2:
            continue
        candidates.add(t)
        week = (clock['timeNs'] - clock['fullBiasNs']) // WEEK_NS
        live = has_pair(signals, week, always)
        if live:
            geometry.add(t)
        if req and req.at <= t < req.end:
            pairs[req].add('timing')
            if live:
                pairs[req].add('continuous_orbits')
            if has_pair(signals, week, sparse):
                pairs[req].add('burst_orbits')

    fixes.sort()
    return dict(badge_outage_s=len(gaps), l1_pair_s=covered(gaps, candidates),
                pair_with_prior_orbits_s=covered(gaps, geometry),
                rejected_clock_fixes=clock_errors, requests=len(requests),
                maximum_active_s=sum(r.end-r.at for r in requests)//1000,
                by_accuracy_m={limit: evaluate(gaps, pairs, geometry, start,
                                              [(t, a) for t, a, h in fixes if h <= limit])
                               for limit in (25, 100, 1000)})


def covered(gaps, values):
    return len(gaps.intersection(t//1000 for t in values))


def evaluate(gaps, pairs, geometry, start, fix):
    epochs = [t for t, _ in fix]

    def stale(t):
        j = bisect_right(epochs, t)
        return t-start >= 30000 and (j == 0 or t-epochs[j-1] >= 30000)

    # An upper bound for a cache populated by another app. Require a *new*
    # observation since both the start of this outage and the previous request.
    cache_age = []
    hits = {0: 0, 5: 0, 10: 0}
    fallback = dict(timing=0, continuous_orbits=0, burst_orbits=0)
    previous = start
    for req, available in pairs.items():
        a = bisect_left(epochs, max(req.since, previous, req.at-600000))
        b = bisect_left(epochs, req.at)
        cached = [t for t, arrival in fix[a:b] if arrival <= req.at]
        if cached:
            cache_age.append((req.at-max(cached))/1000)
        previous = req.end
        c = bisect_left(epochs, req.end)
        fresh = [t for t, arrival in fix[b:c] if arrival < req.end]
        for delay in hits:
            hits[delay] += any(t >= req.at+1000*delay for t in fresh)
        if not fresh:
            for k in available:
                fallback[k] += 1
    return dict(fix_s=covered(gaps, epochs),
                pair_after_30s_without_fix_s=covered(gaps, (t for t in geometry if stale(t))),
                continuous_cache_age_s=stats(cache_age), fresh_windows_by_startup_s=hits,
                pair_windows_without_fix=fallback)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('phone', type=Path)
    parser.add_argument('--ride', type=Path, action='append', required=True)
    parser.add_argument('--window-utc', nargs=2, type=instant, required=True, metavar=('START', 'END'))
    parser.add_argument('--spacing-s', type=int, default=600)
    parser.add_argument('--duration-s', type=int, default=15)
    args = parser.parse_args()
    start, end = args.window_utc
    if not (start < end and 10 < args.duration_s <= args.spacing_s):
        parser.error('specify an increasing time window and 10 < duration <= spacing')
    try:
        gaps, requests = plan(badge_sessions(args.ride), start, end,
                              spacing_s=args.spacing_s, duration_s=args.duration_s)
        with args.phone.open('rb') as f:
            result = replay(checkpoints(f), gaps, requests, start, end)
        print(json.dumps(result, indent=2, allow_nan=False))
    except (OSError, KeyError, TypeError, ValueError, zlib.error) as error:
        parser.exit(1, f'{error}\n')


if __name__ == '__main__':
    main()
