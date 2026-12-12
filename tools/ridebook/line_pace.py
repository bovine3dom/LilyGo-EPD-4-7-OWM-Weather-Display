#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay scheduled passenger legs with a relative running-time profile from local OSM rail tags."""
import argparse
from bisect import bisect_right
from dataclasses import dataclass
import json
from math import ceil, sqrt
from pathlib import Path
import re
import struct
import zlib

from field_alignment import field_index
from tunnel_windows import ROOT

# SPE1: book CRC, line count, cumulative span counts and end-chain, forward/reverse km/h per span.
SPAN = struct.Struct('<fHH')


def speed(value):
    """Plain numeric limits in km/h or mph. Conditional, multiple and ambiguous tags stay unknown."""
    m = re.fullmatch(r'(\d+(?:\.\d+)?)\s*(mph|km/h|kmh|kph)?', (value or '').strip(), re.I)
    if not m:
        return 0
    v = float(m[1]) * (1.609344 if (m[2] or '').lower() == 'mph' else 1.)
    return round(v) if 5 <= v <= 450 else 0


def limits(tags):
    def one(direction):
        for k in ('maxspeed:passenger:'+direction, 'maxspeed:'+direction, 'maxspeed:passenger', 'maxspeed'):
            if k in tags:
                return speed(tags[k])
        return 0
    return one('forward'), one('backward')


def index(paths, sources):
    want = {k for p in paths for a,b in zip(p.xy,p.xy[1:]) for k in ((a,b),(b,a))}
    return edge_limits(want, sources)


def edge_limits(want, sources):
    import national
    rates = {}
    def way(tags):
        v, w = limits(tags)
        def emit(a,b):
            if (a,b) not in want:
                return
            for key, limit in (((a,b),v), ((b,a),w)):
                if limit and rates.setdefault(key,limit) != limit:
                    rates[key] = 0  # ambiguous coincident track
        return emit
    for p in sources:
        national.graph(p,False,on_way=way)
    return rates


def compress(path, rates):
    spans = []
    for a,b,end in zip(path.xy, path.xy[1:], path.d[1:]):
        pair = rates.get((a,b), 0), rates.get((b,a), 0)
        if spans and spans[-1][1:] == pair:
            spans.pop()
        spans.append((end,*pair))
    return spans


def pack(book, paths, rates):
    spans, offsets = [], [0]
    for path in paths:
        spans.extend(compress(path, rates))
        offsets.append(len(spans))
    body = struct.pack('<IH', zlib.crc32(book.read_bytes()),len(paths)) + struct.pack(f'<{len(offsets)}I',*offsets)
    body += b''.join(SPAN.pack(*s) for s in spans)
    return b'SPE1'+struct.pack('<I', zlib.crc32(body))+body


def unpack(data, book, paths):
    if (len(data) < 14+4*(len(paths)+1) or data[:4] != b'SPE1' or
            struct.unpack_from('<IIH',data,4) != (zlib.crc32(data[8:]),zlib.crc32(book.read_bytes()),len(paths))):
        raise ValueError('speed profile header or journey book')
    at = 14+4*(len(paths)+1)
    offsets = struct.unpack_from(f'<{len(paths)+1}I',data,14)
    if offsets[0] or len(data) != at+SPAN.size*offsets[-1]:
        raise ValueError('speed profile length')
    out = {}
    for p,first,last in zip(paths,offsets,offsets[1:]):
        if first >= last or last > offsets[-1] or p.title in out:
            raise ValueError('speed profile index')
        rows = list(SPAN.iter_unpack(data[at+first*SPAN.size:at+last*SPAN.size]))
        previous = 0
        for end,v,w in rows:
            if not (previous < end <= p.d[-1] and all(x==0 or 5<=x<=450 for x in (v,w))):
                raise ValueError('speed profile span')
            previous = end
        if previous != p.d[-1]:
            raise ValueError('speed profile coverage')
        out[p.title] = rows
    return out


@dataclass
class Profile:
    start: float
    sign: int
    distance: list
    seconds: list
    known: float
    stretch: float

    @staticmethod
    def interpolate(x, a, b):
        if not a[0] <= x <= a[-1]:
            raise ValueError('outside running leg')
        i = min(len(a)-2, bisect_right(a,x)-1)
        return b[i]+(b[i+1]-b[i])*(x-a[i])/(a[i+1]-a[i])

    def time(self, chain):
        return self.interpolate((chain-self.start)*self.sign, self.distance, self.seconds)

    def chain(self, elapsed):
        return self.start+self.sign*self.interpolate(elapsed, self.seconds, self.distance)


def profile(spans, start, end, duration):
    """A forward acceleration pass and a reverse braking pass. Keep the two published calls exact."""
    sign = 1 if end > start else -1
    lo, hi = sorted((start,end))
    # Station distances have integer precision. The last geometry vertex uses float metres.
    if not (-.51 <= lo < hi <= spans[-1][0]+.51 and 0 < duration < 86400):
        raise ValueError('invalid running leg')
    run = []
    prev, known = min(0,lo), 0
    for z,forward,back in spans:
        left, right = max(lo,prev), hi if z == spans[-1][0] else min(hi,z)
        prev = z
        if left >= right:
            continue
        limit = forward if sign > 0 else back
        if limit:
            known += right-left
        run.append((left,right,limit))
    if not known:
        return Profile(start,sign,[0,hi-lo],[0,duration],0,1)
    distance, speeds = [0.], []
    for left,right,limit in (run if sign>0 else reversed(run)):
        # Evaluate on segments <=50 m. The scheduled pace supplies a fallback for an untagged link.
        v = limit/3.6 if limit else 1.15*(hi-lo)/duration
        n = max(2,ceil((right-left)/50))
        a = distance[-1]
        z = (right-start if sign>0 else start-left)
        distance.extend(a+(z-a)*(i/n) for i in range(1,n))
        distance.append(z)
        speeds.extend([v]*n)
    cap = [0.] + [min(a,b) for a,b in zip(speeds,speeds[1:])] + [0.]
    for i in range(1,len(cap)):
        cap[i] = min(cap[i],sqrt(cap[i-1]**2+2*.55*(distance[i]-distance[i-1])))
    for i in range(len(cap)-2,-1,-1):
        cap[i] = min(cap[i],sqrt(cap[i+1]**2+2*.70*(distance[i+1]-distance[i])))
    elapsed = [0.]
    for i,v in enumerate(cap[1:]):
        elapsed.append(elapsed[-1]+2*(distance[i+1]-distance[i])/(cap[i]+v))
    # This is a relative time distribution. A stretch below one signals tension with the mapped limits.
    ratio = duration/elapsed[-1]
    seconds = [t*ratio for t in elapsed]
    seconds[-1] = duration
    return Profile(start,sign,distance,seconds,known/(hi-lo),ratio)


def reader(book, path):
    paths,_ = field_index(book,0,0)
    rates = unpack(path.read_bytes(),book,paths)
    return lambda p,a,b,dt: profile(rates[p.title],a,b,dt)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cache',type=Path,help='local build cache with national and journey rail inputs')
    parser.add_argument('output',type=Path)
    parser.add_argument('--book',type=Path,default=ROOT/'travel.bin')
    a = parser.parse_args()
    paths,_ = field_index(a.book,0,0)
    rates = index(paths,[a.cache/'national/rail.osm.pbf',a.cache/'journey/riviera-rail.osm.pbf'])
    data = pack(a.book,paths,rates)
    rows = unpack(data,a.book,paths)
    coverage = {}
    for p in paths:
        known = [0.,0.]
        prev = 0
        for end,v,w in rows[p.title]:
            for i,k in enumerate((v,w)):
                if k:
                    known[i] += end-prev
            prev = end
        coverage[p.title] = [round(100*k/prev,1) for k in known]
    with a.output.open('xb') as f:
        f.write(data)
    print(json.dumps(dict(bytes=len(data), spans=sum(map(len,rows.values())), coverage_pct=coverage)))


if __name__ == '__main__':
    main()
