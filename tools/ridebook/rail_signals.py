#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Attach main and combined OSM signals to their directed approach edges. ODbL 1.0."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
import struct
import zlib

from route_speeds import directed
from rail_spool import EDGE, sha

FORWARD, BACKWARD = 1, 2
HEADER = struct.Struct('<4s32s32sII')


def direction(tags):
    # A distant signal can give advance notice. Only use a stop-capable class.
    if tags.get('railway') != 'signal' or not any(
            tags.get('railway:signal:'+kind, '').lower() not in ('', 'no', 'none')
            for kind in ('main', 'combined')):
        return 0
    return {'forward': FORWARD, 'backward': BACKWARD, 'both': FORWARD | BACKWARD}.get(
        tags.get('railway:signal:direction'), 0)


def read_nodes(path):
    import osmium
    return {n.id: bits for n in osmium.FileProcessor(path, osmium.osm.NODE)
            if (bits := direction(n.tags))}


def approaches(nodes, edges):
    # OSM direction refers to the source way. The spool sorts the two node IDs.
    # Record the traversal which ends at the signal. Reject ambiguous approaches.
    hits = defaultdict(set)
    for i, (a, b, _) in enumerate(edges):
        if nodes.get(b, 0) & FORWARD:
            hits[b].add(2*i+int(a > b))
        if nodes.get(a, 0) & BACKWARD:
            hits[a].add(2*i+int(a < b))
    return sorted(word for node, words in hits.items() if len(words) == 1 or
                  (nodes[node] == 3 and len(words) == 2) for word in words)


def europe(spool, rail, signals, output):
    import osmium
    meta = json.loads((spool/'spool.json').read_text())
    path = spool/'edges.bin'
    if (meta['format'] != 'osm-rail-spool-v1' or meta['missing_allowed']
            or meta['pairs'] >= 2**31 or path.stat().st_size != meta['pairs']*EDGE.size
            or sha(path) != meta['sha256'] or sha(rail) != meta['rail_input_sha256']):
        raise ValueError('Supply the original PBF and its complete railway spool')
    nodes = read_nodes(signals)
    with path.open('rb') as f:
        edges = (e for buf in iter(lambda: f.read(16384*EDGE.size), b'') for e in EDGE.iter_unpack(buf))
        ways = osmium.FileProcessor(rail, osmium.osm.WAY)
        words = approaches(nodes, directed(edges, ways, lambda tags: None))
    data = struct.pack(f'<{len(words)}I', *words)
    header = HEADER.pack(b'SIG1', bytes.fromhex(meta['sha256']), bytes.fromhex(sha(signals)),
                         len(words), zlib.crc32(data))
    with output.open('xb') as f:
        f.write(header)
        f.write(data)
    return dict(directed_nodes=len(nodes), approaches=len(words), bytes=output.stat().st_size,
                sha256=sha(output))


def simplified(ids, simple, xy, nodes, emit):
    # Locate every original approach on its own simplified segment. A
    # parallel track a few metres away can have a different signal.
    i = 0
    for start, end in zip(simple, simple[1:]):
        p, q = xy[start], xy[end]
        dx, dy = q[0]-p[0], q[1]-p[1]
        length2 = dx*dx+dy*dy
        while True:
            a, b = ids[i], ids[i+1]
            i += 1
            if length2:
                for k, bit in ((b, FORWARD), (a, BACKWARD)):
                    if nodes.get(k, 0) & bit:
                        x, y = xy[k]
                        u = min(1., max(0., ((x-p[0])*dx+(y-p[1])*dy)/length2))
                        emit(k, p, q, u, bit)
            if b == end:
                break


def field_bytes(rows, book_crc, pilot_crc):
    # The low bit selects decreasing chainage. A ten-metre bin fits 327 km.
    offsets = [0]
    words = []
    for row in rows:
        words.extend(sorted({2*round(s/10)+bit-1 for s, bit in row}))
        offsets.append(len(words))
    if not rows or len(rows) > 129 or len(words) >= 65536 or any(not 0 <= v < 65536 for v in words):
        raise ValueError('Signal index exceeds the field limits')
    body = struct.pack('<IIH', book_crc, pilot_crc, len(rows))
    body += struct.pack(f'<{len(offsets)+len(words)}H', *offsets, *words)
    return struct.pack('<4sI', b'FSG1', zlib.crc32(body))+body


def field(cache, signals, assets, output):
    from field_alignment import field_index, pilot_path
    import national
    paths, _ = field_index(assets/'travel.bin', 0, 0)
    pilot, pilot_crc = pilot_path(assets/'book.bin')
    paths.append(pilot)
    rows = [set() for _ in paths]
    index = defaultdict(list)
    for i, path in enumerate(paths):
        for j, (a, b) in enumerate(zip(path.xy, path.xy[1:])):
            index[a, b].append((i, j, False))
            index[b, a].append((i, j, True))

    def load(rail, source):
        nodes = read_nodes(source)
        hits = defaultdict(set)

        def emit(k, p, q, u, bit):
            if (p, q) in index:
                hits[k].add((p, q, u, bit))

        def shape(ids, simple, xy):
            simplified(ids, simple, xy, nodes, emit)
            # The original pilot keeps the raw edge geometry.
            if rail == swiss:
                simplified(ids, ids, xy, nodes, raw)

        def raw(k, p, q, u, bit):
            if (p, q) in index:
                for i, j, rev in index[p, q]:
                    if paths[i] is pilot:
                        put(i, j, rev, u, bit)

        def put(i, j, rev, u, bit):
            d = paths[i].d
            s = d[j]+(1-u if rev else u)*(d[j+1]-d[j])
            rows[i].add((round(s), 3-bit if rev else bit))

        national.graph(rail, False, on_shape=shape)
        for k, locations in hits.items():
            if len(locations) > (2 if nodes[k] == 3 else 1):
                continue
            for p, q, u, bit in locations:
                for i, j, rev in index[p, q]:
                    if paths[i] is not pilot:
                        put(i, j, rev, u, bit)

    swiss = cache/'national/rail.osm.pbf'
    riviera = cache/'journey/riviera-rail.osm.pbf'
    load(swiss, signals)
    load(riviera, riviera)
    data = field_bytes(rows, zlib.crc32((assets/'travel.bin').read_bytes()), pilot_crc)
    with output.open('xb') as out:
        out.write(data)
    return dict(approaches=sum(map(len, rows)), bytes=len(data), sha256=sha(output),
                by_line={p.title: len(row) for p, row in zip(paths, rows)})


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest='mode', required=True)
    for mode, keys in [('europe', 'spool rail signals output'), ('field', 'cache signals assets output')]:
        group = modes.add_parser(mode)
        for key in keys.split():
            group.add_argument(key, type=Path)
    args = vars(parser.parse_args())
    run = europe if args.pop('mode') == 'europe' else field
    print(json.dumps(run(**args), ensure_ascii=False))
