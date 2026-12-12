#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Collect parallel platform tracks connected to each field line (OSM, ODbL)."""
import argparse
from bisect import bisect_left
from collections import defaultdict
from heapq import heappop, heappush
from math import hypot
from pathlib import Path
import struct
import zlib

from field_alignment import DIR, STOP, field_index, pilot_path
from tunnel_windows import ROOT
import corridor

CELL = 256


def unit(a, b):
    x, y = b[0]-a[0], b[1]-a[1]
    d = hypot(x, y)
    return (x/d, y/d) if d else (0, 0)


def dot(a, b):
    return a[0]*b[0]+a[1]*b[1]


def stations(table):
    days, n = struct.unpack_from('<HH', table, 24)
    start = 34+days*8
    if table[:4] == b'RDT2':
        start += 4+struct.unpack_from('<H', table, 34)[0]*(12+(days+7)//8)
    elif table[:4] != b'RDT1':
        raise ValueError('station table')
    return [s[:4] for s in STOP.iter_unpack(table[start:start+STOP.size*n])]


def lines(directory):
    book = directory/'travel.bin'
    paths, _ = field_index(book, 0, 0)
    data = zlib.decompress(book.read_bytes()[8:])
    for i, path in enumerate(paths):
        _, _, _, _, _, _, _, off, size, _ = DIR.unpack_from(data, 8+i*DIR.size)
        yield path, stations(zlib.decompress(data[off:off+size]))
    yield pilot_path(directory/'book.bin')[0], stations((directory/'year.bin').read_bytes())


class Network:
    def __init__(self):
        self.adj = defaultdict(list)
        self.xy = {}
        self.ids = defaultdict(set)
        self.refs = defaultdict(list)

    def read(self, source):
        import osmium
        for w in osmium.FileProcessor(source).with_locations('sparse_mem_array').with_filter(osmium.filter.KeyFilter('railway')):
            if not w.is_way() or w.tags['railway'] not in ('rail', 'narrow_gauge'):
                continue
            if w.tags.get('service') not in (None, 'siding', 'crossover'):
                continue
            gauge = w.tags.get('gauge') or ('1000' if w.tags['railway'] == 'narrow_gauge' else '1435')
            ref = w.tags.get('railway:track_ref', '')
            prev = None
            for node in w.nodes:
                b = node.ref
                xy = corridor.xy(node.lon, node.lat)
                self.xy[b] = xy
                self.ids[xy].add(b)
                a, prev = prev, b
                if a is None or a == b:
                    continue
                x, y = self.xy[a]
                d = hypot(x-xy[0], y-xy[1])
                for width in gauge.split(';'):
                    self.adj[a].append((b, width, d))
                    self.adj[b].append((a, width, d))
                if ref and ref[0].isdigit() and d:
                    for i in range(min(x, xy[0])//CELL, max(x, xy[0])//CELL+1):
                        for j in range(min(y, xy[1])//CELL, max(y, xy[1])//CELL+1):
                            self.refs[i, j].append((a, b, ref))

    def approach(self, path, chain, direction):
        # Start on a real vertex of the booked line. An adjacent rail
        # on another level can have identical XY but a different node ID.
        end = path.d[-1] if direction > 0 else 0
        if abs(end-chain) < 180:
            return None
        target = min(1400, abs(end-chain)-10)
        lo, hi = sorted((chain+direction*120, chain+direction*(target+240)))
        indices = range(bisect_left(path.d, lo), min(len(path.d), bisect_left(path.d, hi)))
        for i in sorted(indices, key=lambda k: abs(abs(path.d[k]-chain)-target)):
            ids = self.ids.get(path.xy[i], ())
            if len(ids) != 1 or not 0 <= i-direction < len(path.d):
                continue
            start = next(iter(ids))
            heading = unit(path.xy[i], path.xy[i-direction])
            best = max(((dot(heading, unit(path.xy[i], self.xy[b])), g)
                        for b, g, d in self.adj[start] if d), default=(0, None))
            if best[0] < .85:
                continue
            return self.reachable(start, heading, best[1], abs(path.d[i]-chain)+350)
        return set()

    def reachable(self, start, heading, gauge, budget):
        # State includes the arrival direction. Crossing a switch never
        # permits a train to double back into an unrelated dead end.
        q = [(0., -1, start, heading)]
        seen = set()
        while q:
            cost, a, b, u = heappop(q)
            if (a, b) in seen:
                continue
            seen.add((a, b))
            if cost > budget:
                continue
            for c, width, d in self.adj[b]:
                if c == a or width != gauge:
                    continue
                v = unit(self.xy[b], self.xy[c]) if d else u
                if dot(u, v) > .25:
                    heappush(q, (cost+d, b, c, v))
        return seen

    def extension(self, links, xy, u, start, end, ref):
        """Straight portion of the numbered rail on one side of the stop."""
        # Store length along the reference axis and lateral displacement.
        # Stop at a fork, the end of the number or the first tight bend.
        x, y = xy
        normal = (-u[1], u[0])
        def side(direction):
            a, b = (start, end) if direction > 0 else (end, start)
            points = []
            length, shift = 0, 0
            while True:
                bx, by = self.xy[b]
                delta = bx-x, by-y
                along = direction*dot(delta, u)
                if along < -1 or (points and along <= points[-1][0]):
                    break
                if along > 1:
                    if abs(dot(delta, normal)) > .55*along+1:
                        break
                    d = min(220, int(along))
                    dy = round(d*dot(delta, normal)/along)
                    if any(abs(t*dy/d-v) > 1.5 for t, v in points):
                        break
                    length, shift = d, dy
                    if d == 220:
                        break
                    points.append((along, dot(delta, normal)))
                choices = links[ref, b]-{a}
                if len(choices) != 1:
                    break
                a, b = b, next(iter(choices))
                if b == start or b == end:
                    break
            return length, shift
        return (*side(-1), *side(1))

    def tracks(self, path, chain):
        j = max(1, min(len(path.xy)-1, bisect_left(path.d, chain)))
        a, b = path.xy[j-1:j+1]
        u = unit(a, b)
        p = tuple(x+v*(chain-path.d[j-1]) for x, v in zip(a, u))
        cells = ((i, k) for i in range(int(p[0]//CELL)-1, int(p[0]//CELL)+2)
                 for k in range(int(p[1]//CELL)-1, int(p[1]//CELL)+2))
        segments = {e for cell in cells for e in self.refs.get(cell, ())}
        if len({r for _, _, r in segments}) < 2:
            return u, []
        left, right = (self.approach(path, chain, d) for d in (-1, 1))
        if left is None and right is None:
            return u, []
        def connected(a, b):
            return (left is None or (a, b) in left) and (right is None or (b, a) in right)
        by_ref = {}
        links = defaultdict(set)
        for a, b, ref in segments:
            if not (connected(a, b) or connected(b, a)):
                continue
            links[ref, a].add(b)
            links[ref, b].add(a)
            x, y = self.xy[a]
            i, k = self.xy[b]
            v = unit((x, y), (i, k))
            if abs(dot(u, v)) < .88:
                continue
            delta = p[0]-x, p[1]-y
            d = max(0., min(hypot(i-x, k-y), dot(delta, u)/dot(v, u)))
            xy = round(x+v[0]*d), round(y+v[1]*d)
            offset = xy[0]-p[0], xy[1]-p[1]
            along = abs(dot(offset, u))
            lateral = dot(offset, (-u[1], u[0]))
            if along > 25 or abs(lateral) > 140:
                continue
            ends = (a, b) if dot(v, u) > 0 else (b, a)
            item = (along, abs(lateral), lateral, xy, ends)
            by_ref[ref] = min(item, by_ref.get(ref, item))
        # A track can change reference at the station centre. Count a
        # physical rail once. Prefer the piece nearest the cross-section.
        unique = []
        for ref, (_, _, lateral, xy, ends) in sorted(by_ref.items(), key=lambda pair: (pair[1], pair[0])):
            if all(abs(lateral-prev[0]) > 2.5 for prev in unique):
                unique.append((lateral, ref, xy, self.extension(links, xy, u, *ends, ref)))
        return u, sorted(unique)


def build(directory, graph, verbose=False):
    sections = []
    for path, stops in lines(directory):
        section = bytearray()
        seen = set()
        for station, chain, _, _ in stops:
            if chain in seen:
                continue
            seen.add(chain)
            u, tracks = graph.tracks(path, chain)
            if not 2 <= len(tracks) <= 32:
                continue
            if verbose:
                print(path.title, station, chain, len(tracks), [(r, round(lat), ext) for lat, r, xy, ext in tracks])
            section.extend(struct.pack('<iBbb', chain, len(tracks), round(-127*u[1]), round(127*u[0])))
            for _, _, xy, ext in tracks:
                section.extend(struct.pack('<iiBbBb', *xy, *ext))
        sections.append(section)
    offsets = [0]
    for section in sections:
        offsets.append(offsets[-1]+len(section))
    crc = zlib.crc32((directory/'travel.bin').read_bytes())
    _, pilot_crc = pilot_path(directory/'book.bin')
    raw = struct.pack('<4sIIH',b'PLT2',crc,pilot_crc,len(sections))+struct.pack(f'<{len(offsets)}H',*offsets)+b''.join(sections)
    return struct.pack('<4sI',b'ZLB1',len(raw))+zlib.compress(raw,9)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cache',type=Path)
    parser.add_argument('output',type=Path)
    parser.add_argument('--assets',type=Path,default=ROOT)
    parser.add_argument('--verbose',action='store_true')
    a = parser.parse_args()
    graph = Network()
    for path in ('national/rail.osm.pbf','journey/riviera-rail.osm.pbf'):
        graph.read(a.cache/path)
    data = build(a.assets, graph, a.verbose)
    print('Track pack:',len(data),'bytes, expanded:',len(zlib.decompress(data[8:])))
    a.output.write_bytes(data)


if __name__ == '__main__':
    main()
