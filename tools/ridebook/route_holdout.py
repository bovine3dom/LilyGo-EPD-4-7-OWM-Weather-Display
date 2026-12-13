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


def sample(work, every, waypoints=False):
    # Draw once per directed pair or triple. Count repeated departures once.
    count = 3 if waypoints else 2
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
            for j in range(n-count+1):
                off = (base+j)*curves.MARK.size
                if marks[off+4] or (waypoints and marks[off+curves.MARK.size+4]):
                    continue
                i = (first+j)*stations.CALL.size
                key = tuple(curves.U.unpack_from(calls,i+k*stations.CALL.size)[0] for k in range(count))
                if key in seen or crc32(struct.pack('<'+'I'*count,*key)) % every:
                    continue
                anchors = tuple(curves.U.unpack_from(marks,off+k*curves.MARK.size)[0] for k in range(count))
                seen[key] = (calls[i:i+count*stations.CALL.size],shape,*anchors)
    return list(seen.values())


def hide(work, test, sample):
    test.mkdir()
    (test/'platforms').hardlink_to(work/'platforms')
    for name in ('original', *TABLES[1:]):
        (test/name).touch()
    with (test/'calls').open('wb') as calls, (test/'runs').open('wb') as runs:
        vehicle = first = 0
        for seq, *_ in sample:
            # Give each triple two controls: the same legs as independent runs.
            width = stations.CALL.size
            for part in ((seq[:2*width],seq[width:],seq) if len(seq)==3*width else (seq,)):
                count = len(part)//width
                runs.write(stations.RUN.pack(vehicle, 1, first, 0, count, 0, 0))
                calls.write(part)
                first += count
                vehicle += 1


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


def route_loss(a, b, observed, count=64):
    """Energy distance / 2 between uniform spatial samples on complete corridors, in metres."""
    def sample(line):
        d = line[:,2]
        t = d[0]+(np.arange(count)+.5)*(d[-1]-d[0])/count
        xy = np.column_stack([np.interp(t,d,col) for col in line[:,:2].T])
        scale = np.array([.11132*cos(radians(observed[:,1].mean()/1e6)),.11132])
        return (xy-observed[0,:2])*scale
    def mean(x,y):
        return np.hypot(x[:,None,0]-y[:,0],x[:,None,1]-y[:,1]).mean()
    x,y,z = map(sample,(a,b,observed))
    xx,yy,zz = (mean(t,t)*.5 for t in (x,y,z))
    return np.array([mean(x,z)-xx-zz,mean(y,z)-yy-zz,mean(x,y)-xx-yy])


def fit_prior(groups):
    """Group reverse directions before splitting. Learn solely on the training pairs."""
    train,test = [],[]
    for key, rows in groups.items():
        bucket = crc32(struct.pack('<II',*key)) % 5
        (test if bucket==0 else train).append(np.mean(rows,axis=0))
    def score(p,rows):
        short,long,cross = np.mean(rows,axis=0)[:3]
        return round(float(p*short+(1-p)*long-p*(1-p)*cross),3)
    result = dict(training_pairs=len(train),test_pairs=len(test))
    if not train or not test:
        return result
    short,long,cross = np.mean(train,axis=0)[:3]
    if cross<=1e-6:
        return result
    candidate = round(float(np.clip(.5+(long-short)/(2*cross),.01,.99)),4)
    losses = {name:score(p,test) for name,p in [('short_only',1),('long_only',0),('default',.60),('fitted',candidate)]}
    losses['original_router'] = round(float(np.mean(test,axis=0)[3]),3)
    result.update(fitted_short_prior=candidate, held_out_energy_m=losses)
    # Sensitivity to one large geographical error. Keep both directions in the same group.
    loo = np.sum(train,axis=0)-train
    valid = loo[loo[:,2]>1e-6]
    if len(valid):
        values = np.clip(.5+(valid[:,1]-valid[:,0])/(2*valid[:,2]),.01,.99)
        result['leave_one_pair_out_range'] = [round(float(x),4) for x in (min(values),max(values))]
    return result


def compare(work, test, samples):
    source, inferred = line_reader(work), line_reader(test)
    patterns = (test/'patterns').read_bytes()
    marks = (test/'marks').read_bytes()
    groups = {}
    bins = {name:[] for name in ('all','under_10km','10_to_100km','over_100km')}
    alternate = rescued = both_miss = 0
    for i,_,_,_,pattern in curves.row_stream(test/'sections', curves.SECTION):
        pair, shape, lo, hi = samples[i]
        a = source(shape,lo,hi)
        first,base,_ = curves.PATTERN.unpack_from(patterns,pattern*curves.PATTERN.size)
        b = inferred(first)
        second = curves.U.unpack_from(marks,(base+1)*curves.MARK.size+4)[0] & 0x7fffffff
        errors = np.r_[separation(a,b),separation(b,a)]
        if second:
            c = inferred(second-1)
            other = np.r_[separation(a,c),separation(c,a)]
            alternate += 1
            rescued += int(errors.max()>1000 and other.max()<=450)
            both_miss += int(errors.max()>1000 and other.max()>1000)
            x,y = (curves.U.unpack_from(pair,i*stations.CALL.size)[0] for i in (0,1))
            short,long = sorted((b,c),key=lambda path:path[-1,2])
            loss = route_loss(short,long,a)
            groups.setdefault((min(x,y),max(x,y)),[]).append(np.r_[loss,loss[0 if short is b else 1]])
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
    result['alternatives'] = dict(paired=alternate,recovered_to_450m=rescued,both_over_1km=both_miss,
                                  **fit_prior(groups))
    return result


def compare_windows(work, test, samples):
    """Measure continuity and route error for the same masked A-B-C calls."""
    source, inferred = line_reader(work), line_reader(test)
    patterns = (test/'patterns').read_bytes()
    marks = (test/'marks').read_bytes()
    shapes = {}
    breaks = set()
    for v,_,at,n,pid in curves.row_stream(test/'sections', curves.SECTION):
        if n != 2:
            raise ValueError('expected independent inferred legs')
        shape,base,_ = curves.PATTERN.unpack_from(patterns,pid*curves.PATTERN.size)
        shapes[v,at] = shape
        if curves.U.unpack_from(marks,(base+1)*curves.MARK.size+4)[0] >> 31:
            breaks.add(v)
    independent = complete = joined = matched = changed = 0
    before, after = [], []
    def evaluate(a,b,truth):
        u,v = a[-1,:2],b[0,:2]
        scale = np.array([.11132*cos(radians(u[1]/1e6)),.11132])
        gap = np.linalg.norm((u-v)*scale)
        error = max(np.linalg.norm((p-truth[0][-1,:2])*scale) for p in (u,v))
        worst = max(max(separation(x,y).max(),separation(y,x).max()) for x,y in zip((a,b),truth))
        return gap,error,worst
    for i,(_,shape,lo,mid,hi) in enumerate(samples):
        v = 3*i
        old = (shapes.get((v,0)), shapes.get((v+1,0)))
        new = (shapes.get((v+2,0)), shapes.get((v+2,1)))
        independent += None not in old
        complete += None not in new
        joined += None not in new and v+2 not in breaks
        if None in old or None in new:
            continue
        matched += 1
        # Include every restart in the comparison. A gap still counts as a gap.
        a,b = map(inferred,old)
        c,d = map(inferred,new)
        if v+2 not in breaks and not np.array_equal(c[-1,:2],d[0,:2]):
            raise ValueError('unmarked jump between inferred legs')
        truth = (source(shape,lo,mid),source(shape,mid,hi))
        before.append(evaluate(a,b,truth))
        if np.array_equal(a,c) and np.array_equal(b,d):
            after.append(before[-1])
        else:
            changed += 1
            after.append(evaluate(c,d,truth))
    def metrics(values):
        gap,error,worst = np.asarray(values).T
        return dict(station_gaps=int(sum(gap>0)),gaps_over_50m=int(sum(gap>50)),
                    platform_median_m=round(float(np.median(error)),1),
                    platform_over_100m=int(sum(error>100)),corridor_over_1km=int(sum(worst>1000)),
                    corridor_within_100m=int(sum(worst<=100)))
    return dict(independent_complete=independent,waypoint_complete=complete,connected=joined,
                common=matched,changed=changed,independent=metrics(before) if matched else {},
                waypoints=metrics(after) if matched else {})


def audit(source, spool, speeds, router, every, waypoints=False):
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
        samples = sample(work,every,waypoints)
        test = work/'blind'
        hide(work,test,samples)
        totals = json.loads(subprocess.check_output([router.resolve(), edges.resolve(), speeds.resolve(),
                                                    str(ns[2]), str(meta['pairs'])], cwd=test))
        if not totals['routed']:
            raise ValueError('empty comparison')
        return dict(generation=edition['generation'],every=every,held_out=len(samples),totals=totals,
                    corridors=(compare_windows if waypoints else compare)(work,test,samples))


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('source','spool','speeds','router'):
        p.add_argument(name,type=Path)
    p.add_argument('--every',type=int,default=16)
    p.add_argument('--waypoints',action='store_true',help='compare independent legs with a three-call route')
    a = p.parse_args()
    if a.every<1:
        p.error('supply a positive sampling interval')
    print(json.dumps(audit(a.source,a.spool,a.speeds,a.router,a.every,a.waypoints),indent=2))
