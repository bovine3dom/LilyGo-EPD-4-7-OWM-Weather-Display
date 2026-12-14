# SPDX-License-Identifier: GPL-3.0-only
"""Generalise mapped rail chains for the two smallest display scales."""
from collections import defaultdict
import hashlib
from pathlib import Path
import struct

from mapterhorn_grid import LAT0, LON0, MX, MY
from rail_spool import policy

# Round once, in the same metre grid as the badge. A shared point lets parallel
# tracks and turnout fans merge below one pixel. Add only consecutive way nodes.
def paths(edges):
    links = defaultdict(set)
    for a, b in edges:
        links[a].add(b)
        links[b].add(a)
    # Junctions stay fixed through simplification, even after an earlier
    # walk removed one of the incident edges. Visit closed cycles last.
    ends = {p for p, adjacent in links.items() if len(adjacent) != 2}
    for a in sorted(links, key=lambda p: (p not in ends, p)):
        while links[a]:
            line = [a]
            p = a
            while True:
                q = min(links[p])
                links[p].remove(q)
                links[q].remove(p)
                line.append(q)
                if q in ends or q == a:
                    break
                p = q
            yield line


def simplify(line, tolerance):
    # Iterative Douglas-Peucker. Always compare against a finite segment,
    # including the first chord of a loop.
    todo = [(0, len(line)-1)]
    yield line[0]
    while todo:
        a, b = todo.pop()
        x, y = line[a]
        dx, dy = line[b][0]-x, line[b][1]-y
        length = dx*dx+dy*dy
        worst, split = tolerance*tolerance, None
        for i in range(a+1, b):
            u, v = line[i][0]-x, line[i][1]-y
            t = min(1., max(0., (u*dx+v*dy)/length)) if length else 0
            d = (u-t*dx)**2 + (v-t*dy)**2
            if d > worst:
                worst, split = d, i
        if split is None:
            yield line[b]
        else:
            todo.extend(((split, b), (a, split)))


def encode(edges, tolerance):
    # Each record contains a segment count, start and signed byte deltas in km.
    # An exceptional long straight uses multiple collinear steps.
    unique = set()
    for chain in paths(edges):
        points = list(simplify(chain, tolerance))
        for a, b in zip(points, points[1:]):
            if a != b:
                unique.add((a, b) if a < b else (b, a))
    result = bytearray()
    for chain in paths(unique):
        n = 0
        for a, b in zip(chain, chain[1:]):
            dx, dy = b[0]-a[0], b[1]-a[1]
            steps = (max(abs(dx), abs(dy))+126)//127
            x, y = a
            for i in range(1, steps+1):
                u, v = a[0]+round(dx*i/steps), a[1]+round(dy*i/steps)
                if not n:
                    start = len(result)
                    result.extend(struct.pack('<Bhh', 0, x, y))
                result.extend(struct.pack('<bb', u-x, v-y))
                n += 1
                result[start] = n
                n %= 255
                x, y = u, v
    return result


def check(data):
    if len(data) < 4:
        raise ValueError('Short rail header')
    split = 4+struct.unpack_from('<I', data)[0]
    if not 4 < split < len(data):
        raise ValueError('Check rail level sizes')
    for pos, end in ((4, split), (split, len(data))):
        while pos < end:
            n = data[pos]
            if not n or pos+5+2*n > end:
                raise ValueError('Short rail chain')
            x, y = struct.unpack_from('<hh', data, pos+1)
            pos += 5
            for u, v in struct.iter_unpack('<bb', data[pos:pos+2*n]):
                if not (u or v) or abs(x) > 16000 or abs(y) > 16000:
                    raise ValueError('Check rail coordinates')
                x, y = x+u, y+v
            pos += 2*n


def build(track, pbf):
    import osmium
    if track[:4] != b'RLT1':
        raise ValueError('Check the rail tile source')
    with Path(pbf).open('rb') as f:
        if hashlib.file_digest(f, 'sha256').digest() != track[132:164]:
            raise ValueError('Use the rail PBF that supplied the mounted track object')
    west, south, east, north = struct.unpack_from('<4i', track, 40)
    regional, main = set(), set()
    source = osmium.FileProcessor(pbf, osmium.osm.NODE | osmium.osm.WAY).with_locations('flex_mem')
    for way in source.with_filter(osmium.filter.EntityFilter(osmium.osm.WAY)):
        flags = policy(way.tags)
        if flags is None or flags & 7 > 1 or flags & 32:
            continue
        trunk = way.tags.get('usage') == 'main' or way.tags.get('highspeed') == 'yes'
        prev = None
        for node in way.nodes:
            loc = node.location
            if not loc.valid() or not (west <= (loc.x+50)//100 <= east and south <= (loc.y+50)//100 <= north):
                prev = None
                continue
            point = (round((loc.x*1e-7-LON0)*MX/1000), round((loc.y*1e-7-LAT0)*MY/1000))
            if prev is not None and prev != point:
                edge = (prev, point) if prev < point else (point, prev)
                regional.add(edge)
                if trunk:
                    main.add(edge)
            prev = point
    local = encode(regional, .95)
    wide = encode(main, 2.)
    print(f'Rail chains: regional {len(regional)} links, {len(local)} bytes; main {len(main)} links, {len(wide)} bytes')
    return struct.pack('<I', len(local)) + local + wide
