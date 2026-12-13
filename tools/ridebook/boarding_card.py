#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Bake the offline station keyboard from the same station IDs as the reader."""
import argparse
from collections import defaultdict
import json
from math import cos, hypot, radians
from pathlib import Path
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'field_atlas'))
import card
from host_edition import publish
from ride_directory import CAP, ENTRY, PAGE, ROW
from station_hint import plain, ranks


def build(index, stops, weights):
    magic, tables, size, pages, digest = struct.unpack_from('<4sHHI32s', index)
    if (magic != b'RDI1' or not 1 <= tables <= 5 or size != CAP or stops.stat().st_size != pages * PAGE
            or card.digest(stops) != digest.hex()):
        raise ValueError('Check the ride directory and station names')
    counts = [0] * 5
    sites = []
    with stops.open('rb') as f:
        for i in range(tables):
            _, _, _, start, n, *_, seed = ENTRY.unpack_from(index, 48 + i*ENTRY.size)
            if not n or f.tell() != start * PAGE:
                raise ValueError('Station range')
            counts[i] = n
            for j in range(0, n, CAP):
                pg = f.read(PAGE)
                take = min(n-j, CAP)
                if (pg[:12] != struct.pack('<4sIHH', b'RDS1', start + j//CAP, i, take)
                        or zlib.crc32(pg[:-4], seed) != int.from_bytes(pg[-4:], 'little')):
                    raise ValueError('Station page checksum or address')
                for lat, lon, name in ROW.iter_unpack(pg[12:12+ROW.size*take]):
                    name = name.rstrip(b'\0')
                    if not 0 < len(name) < 40 or b'\0' in name:
                        raise ValueError('Station name')
                    label = plain(name.decode('latin1').lower())
                    sites.append((-weights.get(label, 0), label, len(sites), lat, lon, name))
        if f.tell() != pages * PAGE or len(sites) >= 65535:
            raise ValueError('Station directory size')
    # The table and site number still identify each separate call. Collapse
    # identical local names only for display. Keep remote namesakes separate.
    groups = defaultdict(list)
    raw = bytearray(struct.pack('<4s32sHH5H2x', b'RKB1', digest, len(sites), tables, *counts))
    for _, label, site, y, x, name in sorted(sites):
        for lat, lon, group in groups[label]:
            if hypot((x-lon)*1.1132*cos(radians(y*.00001)), (y-lat)*1.1132) <= 350:
                break
        else:
            group = site
            groups[label].append((y, x, site))
        raw.extend(struct.pack('<iiHH', y, x, site, group))
        raw.extend(name + b'\0')
    packed = struct.pack('<I', len(raw)) + zlib.compress(raw, 9)
    if len(raw) > 2*1024*1024 or len(packed) > 1024*1024:
        raise ValueError('Keyboard exceeds the badge budget')
    return packed, dict(sites=len(sites), groups=sum(map(len, groups.values())), raw=len(raw), packed=len(packed))


def stage(source, generation, target, weights):
    root = source / 'FIELDATLAS'
    old = card.editions(root)
    if not old or old[0][0] != generation or target.exists():
        raise ValueError('Check the input generation and choose a fresh output directory')
    _, slot, previous = old[0]
    def layer(key):
        return card.object_at(root, previous['layers'][key]['sha256'])
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        work = Path(tmp)
        data, stats = build(layer('ride-index').read_bytes(), layer('ride-stops'), weights)
        names = work / 'keyboard'
        names.write_bytes(data)
        ready = work / 'ready'
        stats.update(publish(root, previous, slot, generation+1, ready, {'ride-keyboard': names}))
        ready.rename(target)
    return stats


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('target', type=Path)
    p.add_argument('--generation', type=int, required=True)
    p.add_argument('--ranks', type=Path, help='departures friendly_stations_with_distance.json')
    a = p.parse_args()
    print(json.dumps(stage(a.source, a.generation, a.target, ranks(a.ranks)), indent=2))
