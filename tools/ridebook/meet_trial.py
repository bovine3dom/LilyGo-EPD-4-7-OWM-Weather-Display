#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure opposing timetable traffic on shared single-track candidates. Offline field replay."""
import argparse
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
from math import hypot
import json
from pathlib import Path
import struct
import zlib

from shadow_match import Clock, field_lines
from tunnel_windows import ROOT, edge_key, topology

# A nearby second line can carry the other direction even if its next
# connection lies far away. A distant route around a valley cannot.
RADIUS = 1100
CELL = 512
HOUR = 3600
MAX_TRAVERSAL = 300
BIN = 300
KNOTS = HOUR//BIN+1


def cells(a, b, margin=0):
    for x in range((min(a[0], b[0])-margin)//CELL, (max(a[0], b[0])+margin)//CELL+1):
        for y in range((min(a[1], b[1])-margin)//CELL, (max(a[1], b[1])+margin)//CELL+1):
            yield x, y


def parallel(a, b, c, d):
    """Does another alignment cross any local normal to this edge? Coordinates in metres."""
    x, y = b[0]-a[0], b[1]-a[1]
    u, v = d[0]-c[0], d[1]-c[1]
    dot = x*u+y*v
    length = hypot(x, y)
    if not dot or abs(dot) < .8*length*hypot(u, v):
        return False
    # Check the whole projected overlap, including short parallel edges.
    start = x*(c[0]-a[0])+y*(c[1]-a[1])
    t, w = sorted((-start/dot, (x*x+y*y-start)/dot))
    lo, hi = max(0, t), min(1, w)
    if hi <= lo:
        return False

    def cross(k):
        return x*(c[1]+k*v-a[1])-y*(c[0]+k*u-a[0])
    l, r = sorted((cross(lo), cross(hi)))
    return l <= RADIUS*length and r >= -RADIUS*length


def candidates(nodes, links, used):
    index = defaultdict(list)
    degree = Counter()
    grid = defaultdict(list)
    for i, (a, b, flags) in enumerate(links):
        if flags & 4:  # Trams and light rail
            continue
        p, q = nodes[a], nodes[b]
        if p == q:
            continue
        key = edge_key(p, q)
        if key in used:
            index[key].append(i)
        degree.update((p, q))
        for cell in cells(p, q):
            grid[cell].append(i)
    sole = set()
    for (a, b), ids in index.items():
        if len(ids) != 1 or links[ids[0]][2] & 2:
            continue
        nearby = {k for cell in cells(a, b, RADIUS) for k in grid[cell]}
        if not any(parallel(a, b, nodes[links[k][0]], nodes[links[k][1]])
                   for k in nearby if k != ids[0]):
            sole.add((a, b))
    return sole, {p for p, count in degree.items() if count != 2}


def sections(lines, network, minimum=500):
    used = {edge_key(a, b) for line in lines for a, b in zip(line.path.xy, line.path.xy[1:])}
    single, cuts = candidates(*network, used)
    # Share the cuts across timetable lines, so local and express services
    # refer to the same physical spans. Keep station dwell outside them.
    for line in lines:
        xy, d = line.path.xy, line.path.d
        cuts.update((xy[0], xy[-1]))
        for _, s, *_ in line.stops:
            j = min(len(d)-1, bisect_left(d, s))
            cuts.add(xy[j-1 if j and s-d[j-1] < d[j]-s else j])
    ids = {}
    for line in lines:
        xy, d = line.path.xy, line.path.d
        start = 0
        for j, (a, b) in enumerate(zip(xy, xy[1:]), 1):
            if edge_key(a, b) not in single:
                start = j
                continue
            if b not in cuts and j+1 < len(xy) and edge_key(b, xy[j+1]) in single:
                continue
            if d[j]-d[start] >= minimum and xy[start] != b:
                step = 1 if xy[start] < b else -1
                key = tuple(xy[start:j+1][::step])
                yield line.line_id, (ids.setdefault(key, len(ids)), step, d[start], d[j])
            start = j


def occupations(clock, spans):
    # Times are interpolated between dated UTC calls. Clip a span at a
    # platform when the nearest vertex lies just outside the train's leg.
    for block, step, left, right in spans:
        a, b = (left, right) if clock.dir > 0 else (-right, -left)
        i = bisect_right(clock.s, (a+b)/2)-1
        if not 0 <= i < len(clock.s)-1:
            continue
        x, _, dep, flags = clock.calls[i]
        y, arr, _, end = clock.calls[i+1]
        a, b = max(a, x), min(b, y)
        if (flags | end) & 1 or arr <= dep or b-a < 500:
            continue
        t = clock.passing(i, a)
        u = clock.passing(i, b)
        # Missing passing loops and sparse calls can merge short sections.
        # Limit each side's occupancy estimate to five minutes at the centre.
        h = min(MAX_TRAVERSAL, u-t)/2
        # The source clocks use whole seconds. A shared path can have
        # slightly different floating point chainages in two line books.
        enter, leave = round((t+u)/2-h), round((t+u)/2+h)
        if leave <= enter:
            continue
        while i and clock.calls[i][3] & 2:
            i -= 1
        if not clock.calls[i][3] & 3:
            yield block, step*clock.dir, i, enter, leave


def windows(start, end, opposite, margin=0):
    """Open delay intervals with simultaneous opposing occupation."""
    # For [a,b) against [start+lag,end+lag), lag must lie in (a-end,b-start).
    j = bisect_left(opposite, (start-MAX_TRAVERSAL-margin,))
    while j < len(opposite):
        a, b = opposite[j]
        if a >= end+HOUR+margin:
            break
        if b > start-margin:
            yield a-end, b-start
        j += 1


def occupied(ranges, begin, end):
    # Merge the offset intervals. Duplicate services add zero extra weight.
    total, last = 0, begin
    for lo, hi in ranges:
        lo, hi = max(last, lo), min(end, hi)
        if hi > lo:
            total += hi-lo
            last = hi
    return total/(end-begin)


def conflict(start, end, opposite):
    """Fraction of offsets in [0, 1 h) with simultaneous opposing occupation."""
    return round(255*occupied(windows(start, end, opposite), 0, HOUR))


def profile(start, end, opposite):
    # Include opposing trains just outside the hour at either boundary.
    half = BIN//2
    ranges = list(windows(start, end, opposite, half))
    return [round(15*occupied(ranges, t-half, t+half)) for t in range(0, HOUR+1, BIN)]


def pack(values):
    # Thirteen local samples, then the peak. The estimator can normalise
    # a path with a single indexed read and two adjacent samples.
    nibbles = [*values, max(values)]
    return bytes(a+16*b for a, b in zip(nibbles[::2], nibbles[1::2]))


def audit(traffic):
    """Move one traversal in time. Hold the opposing timetable fixed."""
    offsets = (0, 1, 2, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60)
    counts = defaultdict(Counter)
    for (block, direction), trips in traffic.items():
        opposite = traffic.get((block, -direction), ())
        for start, end in trips:
            load = conflict(start, end, opposite)
            group = 'below_10pct' if load < 26 else 'above_25pct' if load >= 64 else 'middle'
            ranges = list(windows(start, end, opposite))
            hits = [m for m in offsets if any(a < m*60 < b for a, b in ranges)]
            for key in ('all', group):
                counts[key]['n'] += 1
                counts[key].update(hits)
    return {key: dict(traversals=c['n'], overlaps_by_minutes_late={m: c[m] for m in offsets})
            for key, c in counts.items()}


def loads(lines, network, timed=False):
    spans = defaultdict(list)
    lengths = {}
    for idx, span in sections(lines, network):
        spans[idx].append(span)
        lengths[span[0]] = span[3]-span[2]
    # Share the clock-independent part between all dates of a service.
    movements = []
    traffic = defaultdict(set)
    legs = Counter()
    for line in lines:
        for i, (mask, base, first, _, n) in enumerate(line.runs):
            calls = line.calls[first:first+n]
            clock = Clock([(line.stops[j][1], a, d, f) for j, f, a, d in calls])
            passes = list(occupations(clock, spans[line.line_id]))
            for k, (zero, day) in enumerate(line.days):
                if not mask >> k & 1:
                    continue
                legs['all'] += n-1
                if not passes:
                    continue
                key = line.line_id, i, day
                movements.append((key, n-1, zero+base, passes))
                for block, direction, _, a, b in passes:
                    traffic[block, direction].add((zero+base+a, zero+base+b))
    traffic = {k: sorted(v) for k, v in traffic.items()}
    result = {}
    for key, n, zero, passes in movements:
        load = bytearray(n)
        if timed:
            timing = [[0]*KNOTS for _ in range(n)]
        legs['single'] += len({i for _, _, i, _, _ in passes})
        for block, direction, i, a, b in passes:
            # One opposing train can occupy several consecutive blocks.
            # Take the strongest local constraint on this departure.
            opposite = traffic.get((block, -direction), ())
            value = conflict(zero+a, zero+b, opposite)
            load[i] = max(load[i], value)
            if timed:
                local = profile(zero+a, zero+b, opposite)
                timing[i] = list(map(max, timing[i], local))
        if any(load) or (timed and any(map(any, timing))):
            result[key] = bytes(load)
            if timed:
                result[key] += b''.join(map(pack, timing))
            legs['opposing'] += sum(bool(b) for b in load)
            legs['over_quarter'] += sum(b >= 64 for b in load)
    shared = [k for k in lengths if (k, 1) in traffic and (k, -1) in traffic]
    return result, dict(blocks=len(lengths), both_directions=len(shared),
                        bidirectional_km=round(sum(lengths[k] for k in shared)/1000, 1),
                        lines=len(lines), dated_legs=dict(legs), dated_runs_with_exposure=len(result),
                        timetable_shift=audit(traffic))


def encode(rows, book_crc, map_crc, timed=False):
    data = bytearray(struct.pack('<II', book_crc, map_crc))
    for (line, run, date), row in sorted(rows.items()):
        count, remainder = divmod(len(row), 8 if timed else 1)
        if remainder or not 0 < count <= 254 or not any(row):
            raise ValueError('Expected 1 to 254 legs with some opposing traffic')
        data += struct.pack('<BHIB', line, run, date, count)+row
    return struct.pack('<4sI', b'MET2' if timed else b'MET1', zlib.crc32(data))+data


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('output', type=Path)
    p.add_argument('--assets', type=Path, default=ROOT)
    p.add_argument('--timed', action='store_true', help='also retain a five-minute exposure profile per leg')
    args = p.parse_args()
    graph, book = args.assets/'swiss.bin', args.assets/'travel.bin'
    rows, report = loads(field_lines(book, graph), topology(graph), args.timed)
    data = encode(rows, zlib.crc32(book.read_bytes()), zlib.crc32(graph.read_bytes()), args.timed)
    with args.output.open('xb') as f:
        f.write(data)
    print(json.dumps(dict(**report, bytes=len(data)), indent=2))
