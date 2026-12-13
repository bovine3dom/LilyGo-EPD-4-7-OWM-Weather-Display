#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Hide a reproducible sample of qualified publisher legs and compare the recovered corridors."""
import argparse
import json
from math import ceil, cos, radians
import mmap
from pathlib import Path
import struct
import subprocess
import tempfile
from zlib import crc32

import numpy as np
from route_fill import card, curves, FORMATS, stations, TABLES, unpack


def sample(work, every):
    # Draw once per directed pair. Repeated departures and service days have no extra votes.
    marks = (work/'marks').read_bytes()
    patterns = (work/'patterns').read_bytes()
    with (work/'calls').open('rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as calls:
        runs = curves.row_stream(work/'runs', stations.RUN)
        run = next(runs)
        seen = {}
        for vehicle, service, at, n, pid in curves.row_stream(work/'original', curves.SECTION):
            while (run[0],run[3]+run[4]-1) <= (vehicle,at):
                run = next(runs)
            if (vehicle,service) != run[:2] or at < run[3] or at+n > run[3]+run[4]:
                raise ValueError('publisher section outside train')
            shape, base, size = curves.PATTERN.unpack_from(patterns, pid*curves.PATTERN.size)
            if size != n:
                raise ValueError('call count mismatch')
            first = run[2]+at-run[3]
            for j in range(n-1):
                off = (base+j)*curves.MARK.size
                if marks[off+4]:
                    continue
                i = (first+j)*stations.CALL.size
                a = curves.U.unpack_from(calls,i)[0]
                b = curves.U.unpack_from(calls,i+stations.CALL.size)[0]
                if (a,b) in seen or crc32(struct.pack('<II',a,b)) % every:
                    continue
                lo = curves.U.unpack_from(marks,off)[0]
                hi = curves.U.unpack_from(marks,off+curves.MARK.size)[0]
                seen[a,b] = (calls[i:i+2*stations.CALL.size],shape,lo,hi)
    return list(seen.values())


def hide(work, test, sample):
    test.mkdir()
    (test/'platforms').hardlink_to(work/'platforms')
    for name in ('original', *TABLES[1:]):
        (test/name).touch()
    with (test/'calls').open('wb') as calls, (test/'runs').open('wb') as runs:
        for i, (pair, *_) in enumerate(sample):
            runs.write(stations.RUN.pack(i, 1, 2*i, 0, 2, 0, 0))
            calls.write(pair)


def line_reader(root):
    shapes = (root/'shapes').read_bytes()
    vertices = np.memmap(root/'vertices', mode='r', dtype=[('y','<i4'),('x','<i4'),('d','<u4')])
    def line(shape, lo=0, hi=None):
        first,n,length = curves.SHAPE.unpack_from(shapes,shape*curves.SHAPE.size)
        if hi is None:
            hi = length
        v = vertices[first:first+n]
        dist = v['d']
        d = np.r_[lo,dist[dist.searchsorted(lo,'right'):dist.searchsorted(hi)],hi]
        return np.column_stack((np.interp(d,dist,v['x']),np.interp(d,dist,v['y']),d))
    return line


def separation(a,b):
    # Sample the interior by distance. Closest point on any segment of the other line.
    d = a[:,2]
    targets = np.linspace(d[0],d[-1],min(101,max(11,ceil((d[-1]-d[0])/100000)+1)))[1:-1]
    xy = np.column_stack([np.interp(targets,d,col) for col in a[:,:2].T])
    scale = np.array([.11132*cos(radians(xy[:,1].mean()/1e6)),.11132])
    step = np.diff(b[:,:2],axis=0)*scale
    delta = (xy[:,None,:]-b[None,:-1,:2])*scale
    along = np.clip((delta*step).sum(axis=2)/np.maximum(.0001,(step**2).sum(axis=1)),0,1)
    return np.sqrt(((delta-step*along[:,:,None])**2).sum(axis=2).min(axis=1))


def compare(work, test, samples):
    source, inferred = line_reader(work), line_reader(test)
    patterns = (test/'patterns').read_bytes()
    bins = {name:[] for name in ('all','under_10km','10_to_100km','over_100km')}
    for i,_,_,_,pattern in curves.row_stream(test/'sections', curves.SECTION):
        _, shape, lo, hi = samples[i]
        a = source(shape,lo,hi)
        b = inferred(curves.PATTERN.unpack_from(patterns,pattern*curves.PATTERN.size)[0])
        errors = np.r_[separation(a,b),separation(b,a)]
        km = (hi-lo)*1e-5
        row = (float(np.median(errors)),float(errors.max()),abs(1-float(b[-1,2])/(hi-lo)))
        bins['all'].append(row)
        bins['under_10km' if km<10 else '10_to_100km' if km<=100 else 'over_100km'].append(row)
    result = {}
    for key, rows in bins.items():
        if not rows:
            continue
        typical,worst,relative = np.asarray(rows).T
        result[key] = dict(n=len(rows),median_of_medians_m=round(float(np.median(typical)),1),
                           median_worst_m=round(float(np.median(worst)),1),
                           within_100m=int(sum(worst<=100)),within_450m=int(sum(worst<=450)),
                           over_1km=int(sum(worst>1000)),length_within_5pct=int(sum(relative<=.05)))
    return result


def audit(source, spool, speeds, router, every):
    root = source/'FIELDATLAS'
    _,_,edition = card.editions(root)[0]
    def layer(key):
        return card.object_at(root,edition['layers'][key]['sha256'])
    meta = json.loads((spool/'spool.json').read_text())
    edges = spool/'edges.bin'
    with speeds.open('rb') as f:
        if f.read(36) != b'RSP1'+bytes.fromhex(card.digest(edges)):
            raise ValueError('speed index differs from spool')
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        h, ns = unpack(layer('europe-stations'), work, b'RNS2', stations.HEAD.size, b'RNP1', (
            (None,4),('platforms',12),(None,24),(None,4),(None,16),(None,1),('runs',20),('calls',20),(None,1)))
        old,_ = unpack(layer('europe-curves'), work, b'RGP1', curves.HEAD.size, b'RGD1',
                       list(zip(('original', *TABLES[1:]), [f.size for f in FORMATS])))
        if old[8:40] != h[8:40] or old[40:72].hex() != edition['layers']['europe-stations']['sha256'] or any(old[144:4092]):
            raise ValueError('use a matching publisher-only edition')
        samples = sample(work,every)
        test = work/'blind'
        hide(work,test,samples)
        totals = json.loads(subprocess.check_output([router.resolve(), edges.resolve(), speeds.resolve(),
                                                    str(ns[2]), str(meta['pairs'])], cwd=test))
        if not totals['routed']:
            raise ValueError('empty comparison')
        return dict(generation=edition['generation'],every=every,held_out=len(samples),totals=totals,
                    corridors=compare(work,test,samples))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source','spool','speeds','router'):
        p.add_argument(name,type=Path)
    p.add_argument('--every',type=int,default=16)
    a = p.parse_args()
    if a.every<1:
        p.error('supply a positive sampling interval')
    print(json.dumps(audit(a.source,a.spool,a.speeds,a.router,a.every),indent=2))
