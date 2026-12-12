#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Make a speed sheet for the field routes and the original pilot line (OSM, ODbL)."""
import argparse
import json
from pathlib import Path
import struct
import zlib

from field_alignment import RailPath, field_index
from line_pace import index, limits, pack, unpack
from tunnel_windows import ROOT


def pilot_path(book):
    b = book.read_bytes()
    magic, version, count = struct.unpack_from('<4sHH', b)
    if (magic, version) == (b'FATL', 1):
        for tag, start, size, crc in struct.iter_unpack('<4sIII', b[8:8+16*count]):
            if tag != b'PATH':
                continue
            path = b[start:start+size]
            if len(path) != size or zlib.crc32(path) != crc:
                break
            pts = [(round(x), round(y), d) for x, y, d in struct.iter_unpack('<fff', path)]
            return RailPath('Zürich-Chur', pts), crc
    raise ValueError('pilot route')


def pilot_rates(path, source):
    # The pilot uses original OSM node pairs. The field graph simplifies ways.
    import corridor
    import osmium
    want = {key for a, b in zip(path.xy, path.xy[1:]) for key in ((a, b), (b, a))}
    rates = {}
    src = osmium.FileProcessor(source).with_locations('sparse_mem_array')
    for way in src.with_filter(osmium.filter.KeyFilter('railway')):
        if not way.is_way() or way.tags['railway'] != 'rail':
            continue
        v, w = limits(way.tags)
        a = None
        for node in way.nodes:
            b = corridor.xy(node.lon, node.lat)
            if (a, b) in want:
                for key, limit in (((a, b), v), ((b, a), w)):
                    if limit and rates.setdefault(key, limit) != limit:
                        rates[key] = 0
            a = b
    return rates


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cache', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--assets', type=Path, default=ROOT)
    args = parser.parse_args()
    book = args.assets/'travel.bin'
    pilot, crc = pilot_path(args.assets/'book.bin')
    paths, _ = field_index(book, 0, 0)
    swiss = args.cache/'national/rail.osm.pbf'
    rates = index(paths, [swiss, args.cache/'journey/riviera-rail.osm.pbf'])
    raw = pilot_rates(pilot, swiss)
    for key, limit in raw.items():
        rates[key] = limit if rates.get(key, limit) == limit else 0
    paths.append(pilot)
    sheet = pack(book, paths, rates)
    rows = unpack(sheet, book, paths)
    # Bind the extra line to its own geometry. Reuse SPE1 for all directed spans.
    block = struct.pack('<I', crc) + sheet
    result = struct.pack('<4sI', b'ZLB1', len(block)) + zlib.compress(block, 9)
    coverage = {}
    total = known = different = 0
    for name, spans in rows.items():
        start = length = 0
        for end, v, w in spans:
            if v and w:
                length += end-start
                if v != w:
                    different += end-start
            start = end
        coverage[name] = round(100*length/start, 2)
        known += length
        total += start
    args.output.write_bytes(result)
    print(json.dumps(dict(bytes=len(result), spans=sum(map(len, rows.values())), km=round(total/1000, 1),
                          known_km=round(known/1000, 1), directional_km=round(different/1000, 1),
                          coverage_pct=coverage), ensure_ascii=False))


if __name__ == '__main__':
    main()
