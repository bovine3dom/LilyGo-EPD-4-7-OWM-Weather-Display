#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay a measured GNSS uncertainty circle against all passages of a dated train. Host trial."""
import argparse
from dataclasses import dataclass
from datetime import datetime
from math import hypot, isfinite, sqrt


@dataclass(frozen=True)
class Fix:
    utc: float
    x: float
    y: float
    radius: float  # horizontal uncertainty radius in metres, supplied by the observation
    measured: bool = True


def union(intervals):
    out=[]
    for lo,hi in sorted(intervals):
        if out and lo<=out[-1][1]+1e-6:out[-1]=(out[-1][0],max(out[-1][1],hi))
        else:out.append((lo,hi))
    return out


def inside(path,fix):
    if not fix.measured:return []
    if not all(map(isfinite,(fix.x,fix.y,fix.utc,fix.radius))) or fix.radius<=0 or fix.utc<=0:raise ValueError('Measured point, positive time and radius required')
    cuts=[]
    for a,b,lo,hi in zip(path.xy,path.xy[1:],path.d,path.d[1:]):
        dx,dy=b[0]-a[0],b[1]-a[1];span=hypot(dx,dy)
        if not span:continue
        ux,uy=dx/span,dy/span;px,py=fix.x-a[0],fix.y-a[1]
        side=abs(px*uy-py*ux)
        if side>fix.radius:continue
        mid=px*ux+py*uy;half=sqrt(max(0,(fix.radius-side)*(fix.radius+side)))
        left,right=max(0,mid-half),min(span,mid+half)
        if left<=right:cuts.append((lo+(hi-lo)*left/span,lo+(hi-lo)*right/span))
    return union(cuts)


def delay_windows(path,calls,fix):
    """Clock residuals at the time of the fix. Each separated route crossing keeps its own interval."""
    times=[]
    for lo,hi in inside(path,fix):
        for s,arr,dep,flags in calls:
            if lo<=s<=hi and not flags&1:times.append((arr,dep))
        for (s,_,dep,f),(t,arr,_,g) in zip(calls,calls[1:]):
            if (f|g)&1 or s==t or arr<=dep:continue
            left,right=max(lo,min(s,t)),min(hi,max(s,t))
            if left>right:continue
            pair=[dep+(v-s)/(t-s)*(arr-dep) for v in (left,right)];times.append((min(pair),max(pair)))
    return union((fix.utc-b,fix.utc-a) for a,b in times)


def main():
    from shadow_match import ROOT,field_lines,xy
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('date',type=int,help='GTFS service date, YYYYMMDD');p.add_argument('train');p.add_argument('--line',required=True)
    p.add_argument('--at',type=datetime.fromisoformat,required=True,help='time of the measured observation, with UTC offset');p.add_argument('--fix',type=float,nargs=2,required=True,metavar=('LON','LAT'));p.add_argument('--radius',type=float,required=True,metavar='METRES')
    a=p.parse_args()
    if a.at.tzinfo is None:p.error('Supply the UTC offset of the observation')
    fix=Fix(a.at.timestamp(),*xy(*a.fix),a.radius);matched=False
    for line in field_lines(ROOT/'travel.bin',ROOT/'swiss.bin'):
        if line.path.title!=a.line:continue
        for k,(zero,date) in enumerate(line.days):
            if date!=a.date:continue
            for row,(mask,base,first,label,count) in enumerate(line.runs):
                if not mask>>k&1 or line.text(label)!=a.train:continue
                matched=True;calls=[(line.stops[n][1],zero+base+b,zero+base+d,f) for n,f,b,d in line.calls[first:first+count]]
                windows=delay_windows(line.path,calls,fix)
                print(f'{a.train}, row {row}:',', '.join(f'{l/60:+.1f} to {h/60:+.1f} min' for l,h in windows) or 'no timed passage in this circle')
    if not matched:p.error('No dated train on this section')


if __name__=='__main__':main()
