#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare a day of scheduled routes with an unlocated ride. Times are relative to each recording segment."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
from datetime import date
import json
from math import ceil, floor, isfinite
from pathlib import Path

from acquisition import clock_check, load, packets, radio, rf_level, segments
from channel_residuals import ResidualAudit
from shadow_match import Candidate, Clock, field_lines, rank
from tunnel_windows import ROOT, SURFACE, TUNNEL, UNKNOWN


@dataclass
class Pattern:
    line: object
    calls: tuple  # (chain, arrival, departure, flags), seconds relative to the first departure
    services: list
    pace: object = None

    def __post_init__(self):
        self.clock = clock = Clock(self.calls, self.pace)
        self.coverage = clock.coverage(self.line.spans, 0)
        self.by_state = {state: clock.coverage([span for span in self.line.spans if span[2] == state], 0)
                         for state in (TUNNEL, SURFACE)}
        self.pairs = []
        for a, b in self.line.pairs:
            if clock.dir < 0:
                a, b = b, a
            x, y = clock.times(a), clock.times(b)
            if x and y and any(lo <= x[0] < y[1] <= hi for lo, hi in self.coverage):
                self.pairs.append((x[0], y[1]))
        self.pairs.sort()

    def point(self, t):
        for i, ((x, a, d, f), (y, b, _, g)) in enumerate(zip(self.calls, self.calls[1:])):
            if a <= t <= d:
                return None if f & 1 else self.line.path.point(x)
            if d < t <= b:
                return None if (f | g) & 1 else self.line.path.point(self.clock.chain(i, t))
        return None

    def state(self, t, guard):
        lo, hi = t - guard, t + guard
        states = [state for state, intervals in self.by_state.items() if any(l <= lo and hi <= r for l, r in intervals)]
        return states[0] if len(states) == 1 else UNKNOWN


def patterns(line, day, origin, destination, speed=None):
    groups = defaultdict(list)
    for mask, base, first, nm, count in line.runs:
        calls = line.calls[first:first + count]
        names = [line.text(line.stops[i][-1]) for i, *_ in calls]
        if names.count(origin) != 1 or names.count(destination) != 1:
            continue
        calls = calls[names.index(origin):names.index(destination) + 1]
        if len(calls) < 2:
            continue
        t = calls[0][3]
        key = tuple((line.stops[n][1], max(0, a - t), min(d, calls[-1][2]) - t, f) for n, f, a, d in calls)
        direction = 1 if key[-1][0] > key[0][0] else -1
        if any((b[0] - a[0]) * direction <= 0 or a[2] >= b[1] for a, b in zip(key, key[1:])):
            continue
        for k, (zero, service_date) in enumerate(line.days):
            if service_date == day and mask >> k & 1:
                groups[key].append((line.text(nm), zero + base + t))
    pace = (lambda x,y,dt: speed(line.path,x,y,dt)) if speed else None
    return [Pattern(line, key, groups[key], pace) for key in sorted(groups)]


def offsets(events, plan, margin=30):
    """Search one translation of the entire pattern. Keep alternatives with equal hit count."""
    if len(events) < 2 or len(plan.pairs) < 2:
        return None
    # Propose 5 s bins only where both edges could match. Most offsets have at most one vote.
    votes = Counter()
    for e in events:
        for a, b in plan.pairs:
            tolerance = margin + min(60, (b - a) * .08)
            lo = max(e.entry[0] - a, e.exit[0] - b) - tolerance
            hi = min(e.entry[1] - a, e.exit[1] - b) + tolerance
            votes.update(range(5 * ceil(lo / 5), 5 * floor(hi / 5) + 1, 5))
    def translated(rows, shift):
        return tuple((a + shift, b + shift) for a, b in rows)
    candidates = [Candidate((t,), '', '', t, translated(plan.pairs, t), translated(plan.coverage, t))
                  for t, n in votes.items() if n >= 2]
    results = rank(events, candidates, margin)
    if not results or results[0].score.hits < 2:
        return None
    best = results[0]
    bands = []
    for t in sorted(r.candidate.delay for r in results if r.score.hits == best.score.hits):
        if bands and t == bands[-1][1] + 5:
            bands[-1][1] = t
        else:
            bands.append([t, t])
    return dict(paired=best.score.hits, best_departure_s=best.candidate.delay, same_count_bands_s=bands)


def compare(segment, plan, departure, guard):
    counts = defaultdict(Counter)
    for r in segment.rows:
        if r.kind not in (1, 2):
            continue
        t = segment.elapsed(r.ms) - departure
        if not 0 <= t <= plan.calls[-1][1]:
            continue
        c = counts[plan.state(t, guard)]
        if r.kind == 1:
            c['accepted_fixes'] += 1
        else:
            c[rf_level(r)] += 1
            c['measured_gga'] += 1 <= r.quality <= 5
            c['four_at25_q0'] += bool(r.systems and r.quality == 0 and 4 <= r.good_signals <= r.signals <= r.listed < 255)
    return counts


def analyze(plans, segment, departure=None, service=None, delay=0, guard=30, terrain=None):
    epochs, _ = packets(segment)
    _, utc = clock_check(segment, epochs)
    _, events = radio(segment)
    options = []
    for i, plan in enumerate(plans):
        offset = departure
        if service:
            starts = [t for label, t in plan.services if label == service]
            if not starts:
                continue
            if len(starts) != 1 or utc is None:
                raise ValueError('need one scheduled departure and a consistent GPS clock; try --departure-s')
            offset = starts[0] + delay - utc
            if offset > segment.elapsed(segment.rows[-1].ms) or offset + plan.calls[-1][1] < 0:
                raise ValueError('scheduled passage and tentative clock do not overlap')
        item = dict(pattern=i, free_fit=offsets(events, plan))
        if offset is not None:
            audit = ResidualAudit()
            audit.visit(epochs, plan, offset)
            item.update(assumed_departure_s=round(offset, 1), reception=compare(segment, plan, offset, guard),
                        residuals=audit.summary())
            if terrain is not None:
                from gnss_skyline import compare_sky
                item['sky'] = compare_sky(terrain, plan, epochs, offset, guard)
        options.append(item)
    if not options:
        raise ValueError('service absent on this path and date')
    return dict(start_slot=segment.start, complete_fades=len(events), patterns=options)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('day', type=date.fromisoformat)
    p.add_argument('line')
    p.add_argument('origin')
    p.add_argument('destination')
    p.add_argument('capture', nargs='?', type=Path, help='private ride or one FIELDLOG session')
    p.add_argument('--book', type=Path, default=ROOT / 'travel.bin')
    p.add_argument('--map', type=Path, default=ROOT / 'swiss.bin')
    p.add_argument('--from-slot', type=int, default=0)
    p.add_argument('--one-segment', action='store_true', help='use the first segment after --from-slot')
    a = p.add_mutually_exclusive_group()
    a.add_argument('--departure-s', type=float, help='assumed departure relative to the first record, in seconds')
    a.add_argument('--service', help='use the tentative NAV clock and this dated train label')
    p.add_argument('--delay-s', type=int, default=0, help='assumed delay when using --service')
    p.add_argument('--guard-s', type=int, default=30, help='margin for portal times')
    p.add_argument('--dem', type=Path, help='directory with local Copernicus 90 m elevation tiles')
    p.add_argument('--profile', type=Path, help='optional line_pace.py file for running times')
    args = p.parse_args()
    if args.guard_s < 0 or (args.delay_s and not args.service) or not isfinite(args.departure_s or 0):
        p.error('check guard, delay and departure')
    if not args.capture and (args.service or args.departure_s is not None or args.from_slot or args.one_segment):
        p.error('supply a recording for alignment')
    try:
        lines = [l for l in field_lines(args.book, args.map) if l.path.title == args.line]
        if len(lines) != 1:
            p.error('supply a unique field section name')
        line, = lines
        from line_pace import reader
        speed = reader(args.book, args.profile) if args.profile else None
        plans = patterns(line, int(args.day.strftime('%Y%m%d')), args.origin, args.destination, speed)
        if not plans:
            p.error('check the section, date and direction')
        terrain = None
        if args.dem:
            from gnss_skyline import Terrain, sky_profile
            terrain = Terrain(args.dem)
        result = dict(templates=[])
        for i, plan in enumerate(plans):
            desc = dict(pattern=i, services=len(plan.services), duration_s=plan.calls[-1][1],
                        tunnels_s=[(round(a), round(b)) for a, b in plan.pairs])
            if terrain is not None:
                desc['terrain'] = sky_profile(terrain, plan)
            result['templates'].append(desc)
        if args.capture:
            runs = list(segments(load(args.capture), args.from_slot))
            if args.one_segment:
                runs = runs[:1]
            if (args.service or args.departure_s is not None) and len(runs) != 1:
                p.error('select a single recording segment for a specified departure')
            result['segments'] = [analyze(plans, s, args.departure_s, args.service, args.delay_s,
                                          args.guard_s, terrain) for s in runs]
        print(json.dumps(result, indent=2, allow_nan=False))
    except (OSError, ValueError) as error:
        p.error(str(error))


if __name__ == '__main__':
    main()
