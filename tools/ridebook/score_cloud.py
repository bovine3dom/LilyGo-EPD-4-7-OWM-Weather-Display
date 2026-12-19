#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check actual European badge distributions against withheld Sidecar positions."""
import argparse
from collections import Counter, defaultdict
import json
from math import cos, erf, exp, fsum, hypot, isfinite, pi, sin, sqrt
import os
from pathlib import Path
from statistics import fmean
import struct
import subprocess
import tempfile
import zlib

from decode_flight import ROW, slots
from flight_report import HORIZONS, U32, stats, xy
from phone_forecast import read_fixes
from phone_gnss import badge_sessions, badge_time_ms, nearest, project
from utc_windows import excluded, parse_with_windows


R68 = 1.5096  # Same isotropic receiver model as the energy score.
LEVELS = (50, 80, 90, 95)
# Integrate the upper half of the disk in strips, z = limit * sin(angle).
# The substitution removes the vertical tangent at the edge of the disk.
_STEP = pi / 64
_STRIPS = tuple((sin((i+.5)*_STEP), cos((i+.5)*_STEP)) for i in range(32))


def radial_rank(points, centre_x, centre_y, error, sigma):
    """Probability of a phone report at least as close to the marker as this one."""
    # For each point, rotate the horizontal axis towards the marker.
    # Given the vertical error z, the horizontal interval has half-width x.
    # Integrate its Gaussian probability. Nine sigmas bound the discarded
    # tail below floating point precision. Distances are in units of sigma.
    radius = error / sigma
    limit = min(radius, 9.)
    strips = []
    for s, c in _STRIPS:
        z = limit*s
        width = sqrt(max(0., radius*radius - z*z))
        weight = _STEP * limit*c * exp(-.5*z*z) / sqrt(2*pi)
        strips.append((width, weight))

    def inside(d):
        if radius-d >= 9:
            return 1.
        if d-radius >= 9:
            return 0.
        return fsum(w * (erf((x-d)/sqrt(2)) + erf((x+d)/sqrt(2))) for x, w in strips)

    p = fsum(w * inside(hypot(a-centre_x, b-centre_y)/sigma) for a, b, w, _ in points)
    return min(1., max(0., p / fsum(w for _, _, w, _ in points)))


def coverage(rows):
    """Observed percentage inside each nominal predictive disk."""
    return {str(level): round(100 * fmean(r['radial_rank'] <= level/100 for r in rows), 2)
            for level in LEVELS}


class Cloud(list):
    """The optional key extension belongs to the validated point rows."""
    extra_keys = ()


def unpack(data, index, h):
    """Validate the entire group before returning any probability mass."""
    packed = 6 <= h.sigma_m <= 8
    layout = h.sigma_m - 3 if packed else h.sigma_m
    local = layout in (2, 5)
    walking = layout == 3
    area = layout in (4, 5)
    extended = h.line > 2 and bool(h.run)
    groups = (h.run + 3) // 4
    if (layout not in (1, 2, 3, 4, 5) or (local and h.line < 1)
            or (area and (h.line < 0 or h.flags & 1 or not h.run and not h.flags & 128))
            or ((local or area) and h.course_deg not in range(h.line + local or 6)
                and not (area and h.course_deg == 255))
            or (walking and (h.line != -1 or h.run != (12 if packed else 144))) or (h.line == -1 and h.run and not walking)
            or h.run > 512 or h.systems != groups + extended
            or not -1 <= h.line <= 6 or (h.utc and h.receiver_tod_ms >= 1000)
            or bool(h.flags & 4) != xy(h) or bool(h.run) != (bool(h.flags & 4) and not h.flags & 128)):
        return None
    points = Cloud()
    for i in range(h.systems):
        start = (index + i + 1) * ROW.size
        raw = data[start:start+ROW.size]
        r = next(slots(raw), None)
        if (not r or r.kind != 25 or r.boot != h.boot or r.ms != h.ms or r.utc != h.utc
                or r.view != h.view or r.sigma_m != i or r.systems != h.systems):
            return None
        if i == groups:
            if r.flags != 2 or r.listed != h.line - 2:
                return None
            points.extra_keys = tuple(struct.unpack_from('<II', raw, 16+8*j) for j in range(r.listed))
            continue
        if r.flags != 1 or r.listed != min(4, h.run - i*4):
            return None
        for j in range(r.listed):
            x, y, w = struct.unpack_from('<fff', raw, 16+j*12)
            branch = raw[64+j]
            if (not all(map(isfinite, (x, y, w))) or w <= 0
                    or branch >= (1 if walking else h.line + local or 6) and not (area and branch == 255)):
                return None
            points.append((x, y, w, branch))
    if packed and points:
        branch = 0 if walking else 255
        grid = [p for p in points if p[3] == branch]
        rails = len(points)-len(grid)
        side = 12 if rails <= 48 else 6 if rails <= 156 else 4
        if rails > 496 or len(grid) != side or points[rails:] != grid:
            return None
        mass = fsum(p[2] for p in grid)
        points[rails:] = [(x, y, px*py/mass, branch)
                                  for x, _, px, _ in grid for _, y, py, _ in grid]
    if area and points and (sum(p[3] == 255 for p in points) not in (16, 36, 144)
                            or not any(p[3] == h.course_deg for p in points)):
        return None
    if points and abs(sum(p[2] for p in points) - 1) > .00011:
        return None
    return points


def service_weights(h, points):
    if h.line < 1:
        return []
    keys = [(h.station, h.date), (h.measured_chain_or_unused_m, h.prior_chain_m & U32)]
    keys = keys[:h.line]
    if h.line > 2:
        keys.extend(points.extra_keys)
    if h.sigma_m in (2, 5, 8):
        keys.append(keys[0])
    rows = []
    for i, (key, day) in enumerate(keys):
        unlisted = i == h.line and h.sigma_m in (5, 8)
        rows.append(dict(table=None if unlisted else key >> 26,
                         run=None if unlisted else key & ((1 << 26)-1), day=None if unlisted else day,
                         marker=h.course_deg == i, weight=sum(w for _, _, w, branch in points if branch == i),
                         local_rail=i == h.line, unlisted=unlisted))
    return rows


def phone_inputs(data):
    # Also guard against a cache transfer in a later recording, or a reply
    # which the badge received just before a phone log was interrupted.
    shared = set()
    for r in slots(data):
        if r and r.utc:
            if (r.kind == 19 and r.flags & 8 or r.kind == 26 and r.flags & 2
                    or r.kind == 27 and r.flags == 1):
                shared.add(r.utc*1000 + r.measured_chain_or_unused_m)
            if r.kind == 1 and r.flags & 64 and r.receiver_tod_ms < 86400000:
                shared.add(badge_time_ms(r))
    return shared


def compare(data, fixes, windows=(), *, connections=False):
    counts, matches, used = Counter(), [], set()
    times, inputs = sorted(fixes), phone_inputs(data)
    for i, h in enumerate(slots(data)):
        if not h or h.kind != 24:
            continue
        counts['headers'] += 1
        if h.listed == 254:
            depth = (h.quality & 255) + 256*(h.signals & 255)
            counts['queue_samples'] += 1
            counts['before_write_threshold'] += depth < 192
            counts['skipped_pressure'] += h.good_signals & 255
            counts['skipped_unavailable'] += h.sats_used & 255
            counts['deferred_batches'] += h.fourth_cn & 255
        departure = h.line == 0 and h.date == 0x31545044  # DPT1, in the unused service keys
        if departure:
            counts['departure_clocks'] += 1
        points = unpack(data, i, h)
        if points is None:
            counts['damaged'] += 1
            continue
        if (h.line == -1) != connections:
            counts['rail' if connections else 'connection'] += 1
            continue
        if not h.utc:
            counts['undated'] += 1
            continue
        stamp = h.utc*1000 + h.receiver_tod_ms
        if excluded(windows, stamp):
            counts['excluded'] += 1
            continue
        if not points:
            counts['invalid' if h.flags & 128 else 'no_marker'] += 1
            continue
        counts['partial' if h.flags & 2 else 'complete'] += 1
        target = nearest(times, stamp)
        if target is None or abs(target-stamp) > 750 or any(min(stamp, target) < b and max(stamp, target) >= a for a, b in windows):
            counts['no_reference'] += 1
            continue
        f = fixes[target]
        if f.get('shared') or target in inputs:
            counts['shared'] += 1
            continue
        if target in used:
            counts['duplicate_reference'] += 1
            continue
        used.add(target)
        x, y = project(f['lon'], f['lat'])
        age = h.age_ms
        row = dict(utc_ms=stamp, target_ms=target, offset_ms=target-stamp,
                   since_fix_ms=None if age == U32 else age, radius_m=f['accuracyM'],
                   marker_error_m=hypot(h.x_m-x, h.y_m-y), partial=bool(h.flags & 2),
                   omitted_rail_mass=None if h.spread_m == 65535 else h.spread_m/65534,
                   manual=bool(h.flags & 1), timetable_only=bool(h.flags & 8),
                   endurance=bool(h.flags & 32), platform=bool(h.flags & 64),
                   connection=connections, candidates=h.candidates, routes=service_weights(h, points),
                   area_mass=sum(w for _, _, w, branch in points if branch == 255))
        if departure:
            row.update(observed_stand_ms=h.station, clock_depart_120s=h.measured_chain_or_unused_m/1e6,
                       clock_depart_600s=h.prior_chain_m/1e6)
        row['radial_rank'] = radial_rank(points, h.x_m, h.y_m, row['marker_error_m'], row['radius_m']/R68)
        matches.append((row, x, y, points))
    if matches:
        score(matches)
    return dict(records=dict(counts), paired=len(matches)), [m[0] for m in matches]


def score(matches):
    # Limit pipe buffers for multi-day recordings. The compiler sees only
    # the scorer source. Coordinates stay in the local process pipes.
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'score'
        subprocess.run(['g++', '-std=c++17', '-O2', Path(__file__).with_suffix('.cpp'), '-o', exe], check=True)
        for start in range(0, len(matches), 256):
            batch = matches[start:start+256]
            request = []
            for row, x, y, points in batch:
                request.append(f"{len(points)} {x} {y} {row['radius_m']/R68}")
                request.extend(f'{a} {b} {w}' for a, b, w, _ in points)
            result = subprocess.run([exe], input='\n'.join(request)+'\n', text=True, stdout=subprocess.PIPE, check=True)
            for (row, *_), line in zip(batch, result.stdout.splitlines(), strict=True):
                row['energy_m'], row['raw_m'], row['spread_m'], row['predictive_spread_m'] = map(float, line.split())


def summarize(rows):
    groups = defaultdict(list)
    for r in rows:
        ms = r['since_fix_ms']
        age = 'no fix yet' if ms is None else HORIZONS[sum(ms >= t for t in (10000, 60000, 300000, 1800000))]
        source = ('connection' if r.get('connection') else 'manual' if r['manual'] else
                  'unassigned' if r.get('area_mass', 0) > .5 else 'automatic' if r['routes'] else 'graph')
        local_leads = any(t['marker'] and t['local_rail'] for t in r['routes'])
        key = ('retained' if r['partial'] else 'complete', source, local_leads, age)
        groups[key].append(r)
    return [dict(scope=scope, source=source, local_leads=local_leads, fix_age=age, n=len(g),
                 mean_energy_m=round(fmean(r['energy_m'] for r in g), 2),
                 coverage_pct=coverage(g),
                 omitted_rail_mass=stats([r['omitted_rail_mass'] for r in g if r['omitted_rail_mass'] is not None]),
                 mean_raw_m=round(fmean(r['raw_m'] for r in g), 2),
                 marker_error_m=stats([r['marker_error_m'] for r in g]),
                 phone_radius_m=stats([r['radius_m'] for r in g]),
                 absolute_offset_ms=stats([abs(r['offset_ms']) for r in g]))
            for (scope, source, local_leads, age), g in sorted(groups.items())]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ride', type=Path, action='append', required=True, help='one FIELDLOG boot folder or .ride file; repeat per boot')
    parser.add_argument('--phone', type=Path, action='append', default=[], help='Sidecar continuous export; repeat per file')
    parser.add_argument('--pairs', type=Path, help='write private comparison rows to a new JSONL file')
    parser.add_argument('--connections', action='store_true', help='score only explicit Between trains intervals')
    args = parse_with_windows(parser)
    try:
        fixes = read_fixes(args.phone, args.exclude_utc, float('inf'))
        report, rows = compare(badge_sessions(args.ride), fixes, args.exclude_utc, connections=args.connections)
        if args.pairs:
            with open(args.pairs, 'x', opener=lambda p, flags: os.open(p, flags, 0o600)) as f:
                for r in rows:
                    print(json.dumps(r, allow_nan=False), file=f)
        print(json.dumps(dict(**report, scores=summarize(rows)), indent=2, allow_nan=False))
    except (OSError, ValueError, KeyError, TypeError, zlib.error, subprocess.CalledProcessError) as error:
        parser.exit(1, f'{error}\n')


if __name__ == '__main__':
    main()
