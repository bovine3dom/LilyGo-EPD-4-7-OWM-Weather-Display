#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Index dated continuations across field tables, including GTFS in-seat transfers."""
import argparse
from collections import defaultdict, Counter
import gzip
import json
from pathlib import Path
import struct
import zlib

from field_book import uid
from field_services import DATES
from national import display
from picker_ends import field_tables

# Five bits for a field table, eleven for its run. A mask uses one bit
# per date. Bit 7 moves the next trip to the next service day.
EDGE = struct.Struct('<HHHB')
CALL = struct.Struct('<II')


def aliases(path):
    data = path.read_bytes()
    magic, n, size, crc = struct.unpack_from('<4sHHI', data)
    if magic != b'PLS1' or len(data) != 12+14*n+8*size or zlib.crc32(data[12:]) != crc:
        raise ValueError('Field station identity')
    return dict(struct.iter_unpack('<II', data[12+14*n:]))


def joins(tables, places, feeds, stats):
    """Match complete call slices, including both clocks, inside each source row."""
    # A provider can publish a longer version of the same train. Join
    # station IDs with the badge's verified cross-provider aliases.
    def call(k, a, d, f):
        return places.get(k, k), a, d, f

    lookup = defaultdict(list)
    for i, t in enumerate(tables):
        if i >= 32 or len(t.runs) > 2048:
            raise ValueError('Field run index overflow')
        for j, r in enumerate(t.runs):
            seq = tuple(call(*c) for c in r.seq)
            lookup[r.label, *seq[:2]].append((i << 11 | j, r.mask, seq))

    edges = defaultdict(int)
    for feed in feeds:
        pub = feed['publisher']
        starts, ends = defaultdict(list), defaultdict(list)
        for u, (label, mask, seq) in enumerate(feed['trips']):
            label = display(label)[:31].decode('latin1')
            seq = tuple(call(uid(pub, v[0]), *v[1:]) if v else None for v in seq)
            # Map one source row at a time. Two trains that share a
            # number, a platform and a clock can still be separate trips.
            here = defaultdict(list)
            for k in range(len(seq)-1):
                for code, active, part in lookup.get((label, seq[k], seq[k+1]), ()):
                    days = mask & active
                    if not days or part != seq[k:k+len(part)]:
                        continue
                    last = k+len(part)-1
                    if k == 0:
                        starts[u].append((code, days))
                    if last == len(seq)-1:
                        ends[u].append((code, days))
                    for prev, active in here[k]:
                        if prev != code and active & days:
                            edges[prev, code, 0] |= active & days
                            stats['map_cuts'] += 1
                    here[last].append((code, days))
        # Type 4 can change the number and route of the vehicle. The
        # publisher identifies the pair. Keep every dated coupling branch.
        for u, v, days, shift in feed['in_seat']:
            for prev, a in ends[u]:
                for nxt, b in starts[v]:
                    active = days & a & (b >> shift)
                    if active and prev != nxt:
                        edges[prev, nxt, shift] |= active
                        stats['in_seat'] += 1
    return edges


def pack(tables, edges):
    def run(code):
        return tables[code >> 11].runs[code & 2047]
    records, patterns, calls = bytearray(), {}, bytearray()
    for (prev, nxt, shift), days in sorted(edges.items()):
        r = run(nxt)
        origin = run(prev).seq[-1][1] - shift * 86400
        # Share the arrival offsets of repeated stopping patterns. Keep
        # the call indices of passing points for the on-device handover.
        if r.seq[0][2] < origin or not 0 < days < 128 or shift not in (0, 1):
            raise ValueError('Through-service chronology')
        part = bytes([len(r.seq)-1]) + b''.join(
            CALL.pack(0 if f & 2 else k, a-origin) for k, a, _, f in r.seq[1:])
        if part not in patterns:
            patterns[part] = len(calls)
            calls.extend(part)
        records.extend(EDGE.pack(prev, nxt, patterns[part], days | shift << 7))
    n = EDGE.size
    delta = records[:n] + bytes((x-y) & 255 for x, y in zip(records[n:], records))
    return len(records), len(calls), zlib.compress(delta+calls, 9)


def build(app, directory, output):
    tables = list(field_tables(app/'travel.bin'))
    dates = [int(d.strftime('%Y%m%d')) for d in DATES]
    if len(dates) > 7 or any(t.dates != dates for t in tables):
        raise ValueError('Field calendar mismatch')
    places = aliases(app/'places.bin')
    def feeds():
        for path in sorted(directory.glob('calls-*.json.gz')):
            with gzip.open(path, 'rt') as f:
                feed = json.load(f)
            if 'in_seat' not in feed:
                raise ValueError(f'Rebuild {path.name} with field_services.py')
            yield feed
    stats = Counter()
    edges = joins(tables, places, feeds(), stats)
    if not edges:
        raise ValueError('Empty continuation index')
    size, calls, data = pack(tables, edges)
    lines = ['// SPDX-License-Identifier: GPL-3.0-only',
             '// Generated by tools/ridebook/through_index.py from the dated field feeds.',
             '#pragma once', '#include <cstdint>', 'namespace badge::through {',
             f'inline constexpr unsigned EdgeBytes={size},CallBytes={calls};',
             'inline constexpr uint32_t Dates[]={'+','.join(map(str, dates))+'};',
             'inline constexpr uint32_t Checksums[]={'+','.join(str(t.crc)+'u' for t in tables)+'};',
             'inline constexpr uint8_t Data[]={']
    for i in range(0, len(data), 24):
        lines.append('    '+','.join(map(str, data[i:i+24]))+',')
    output.write_text('\n'.join(lines+['};', '}', '']))
    stats.update(edges=len(edges), bytes=len(data), ram=size+calls)
    return dict(stats)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('journey', type=Path)
    p.add_argument('--app', type=Path, default=Path(__file__).resolve().parents[2]/'firmware/atlas_pro')
    a = p.parse_args()
    print(build(a.app, a.journey, a.app/'src/through_index.h'))
