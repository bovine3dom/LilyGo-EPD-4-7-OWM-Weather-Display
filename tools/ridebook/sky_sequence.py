#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare positions on the same scheduled train with a fixed delay difference. Work entirely offline."""
import argparse
from collections import Counter, defaultdict, deque
from datetime import date
import json
from math import isfinite
from pathlib import Path
import subprocess
import numpy as np

from acquisition import channels, clock_check, load, packets, segments
from acquisition_route import ROOT, SURFACE, field_lines, patterns
from line_pace import reader
from orbit_trial import sight
from sky_trace import snapshots

CADENCE = 30
WINDOW = 10


def horizons(plan, times, guard, probe, sky):
    """Use only the exact rail cell for each of the three positions. A missing cell leaves a gap."""
    query = {}
    controls = {}
    for t in sorted(times):
        if plan.state(t,guard) != SURFACE:
            continue
        sites = tuple(plan.point(t+d) for d in (-guard,0,guard))
        if None in sites:
            continue
        controls[t] = tuple(query.setdefault(site,len(query)) for site in sites)
    if not query:
        return {}
    lines = ''.join(f'{key} {x:.10f} {y:.10f}\n' for (x,y),key in query.items())
    data = json.loads(subprocess.check_output([probe,sky,'--exact'],input=lines.encode('ascii')))
    out = {}
    for t,keys in controls.items():
        values = [data[str(k)] for k in keys]
        if all(v is not None for v in values):
            h = np.asarray(values)
            if h.shape != (3,72) or not np.all(((h>=0)&(h<=90)) | (h==255)):
                raise ValueError('invalid skyline reply')
            out[t] = h
    return out


def visibility(h, az, el):
    """Return +1 for clear, -1 for blocked and 0 for unknown. Require agreement across the full guard."""
    k = np.floor(np.nan_to_num(az)/5+.5).astype(int)
    ix = (k[...,None]+[-1,0,1])%72
    bottom = h.min(axis=0)[ix].min(axis=-1)
    top = h.max(axis=0)[ix].max(axis=-1)
    valid = (top <= 90) & (el >= 5) & (el <= 90) & np.isfinite(az)
    return np.where(valid & (el > top+5), 1, np.where(valid & (el+5 < bottom), -1, 0))


class Window:
    """One vote per PRN per recent window. A vehicle seen twice still gives one potential witness."""
    def __init__(self):
        self.rows = deque()
        self.totals = Counter()

    def feed(self, clear, opposite, count):
        self.rows.append((clear,opposite))
        if len(self.rows)>WINDOW:
            self.rows.popleft()
        if not count or len(self.rows)<WINDOW:
            return
        recent, any_side = [np.logical_or.reduce(col).sum(axis=-1) for col in zip(*self.rows)]
        self.totals.update(samples=len(recent), instant=int(clear.any(axis=-1).sum()),
                           recent=int((recent>0).sum()), distinct_two=int((recent>=2).sum()),
                           either_side_now=int(opposite.any(axis=-1).sum()),
                           either_side_recent=int((any_side>0).sum()))


def opportunities(plan, track, final, shifts):
    """Replay one moving route across historical start times. Use GPS vectors only, without synthetic RF."""
    a = np.fromfile(final,dtype='<f4')
    if not a.size or a.size%(96*32*3):
        raise ValueError('expected complete days of GPS final positions')
    days = a.reshape(-1,96,32,3)
    ok = np.linalg.norm(days,axis=-1)
    if not np.all(((ok>2.4e7)&(ok<2.9e7)) | np.isnan(ok)) or np.any(np.isfinite(ok).sum(axis=-1)<24):
        raise ValueError('invalid GPS positions')
    duration = plan.calls[-1][1]
    starts = np.arange(95-duration//900)
    if not len(starts):
        raise ValueError('select a shorter route segment')
    windows = {s:Window() for s in shifts}
    empty = np.zeros((len(starts)*len(days),32),dtype=bool)
    for t in range(0,duration+1,CADENCE):
        if t in track:
            # Interpolate between adjacent quarter-hour positions within the same day.
            i, part = divmod(t,900)
            x = days[:,starts+i].reshape(-1,32,3)
            if part:
                x = x+(days[:,starts+i+1].reshape(-1,32,3)-x)*(part/900)
            vec = sight(x, (*plan.point(t),0))
            az = np.rint(np.degrees(np.arctan2(vec[...,0],vec[...,1]))%360)
            el = np.rint(np.degrees(np.arcsin(np.clip(vec[...,2],-1,1))))
            primary = visibility(track[t],az,el)
        for shift, window in windows.items():
            if t not in track or t+shift not in track:
                window.feed(empty,empty,False)
                continue
            other = visibility(track[t+shift],az,el)
            window.feed((primary==1)&(other==-1),primary*other==-1,True)
    return dict(days=len(days), starts_per_day=len(starts), shifts_s={s:w.totals for s,w in windows.items()})


def observations(segment, epochs, departure, status):
    for t,values in snapshots(segment,status):
        for v in values.values():
            if v.el is not None and v.el >= 5:
                yield t-departure,'GSV:'+v.group,v.sv,v.az,v.el,v.power
    # Keep CASIC and NMEA separate. They can describe the same satellite at the same time.
    for e in epochs:
        for name in ('gps','glo'):
            if name not in e.parts:
                continue
            for sv,v in channels(e.parts[name]).items():
                az,el,cn = v['azimuth_deg'],v['elevation_deg'],v['cn_dbhz']
                if (v['prediction_flags']&0xd0 in (0x40,0xc0) and 0<=az<=360 and 5<=el<=90 and cn<=99):
                    yield e.t-departure,'CASIC:'+name,sv,az,el,cn


def contrast(observed, track, shifts):
    counts, ids = defaultdict(Counter), defaultdict(set)
    for t,source,sv,az,el,power in observed:
        if t not in track:
            continue
        centre = visibility(track[t],az,el)
        if not centre:
            continue
        for offset in (*shifts,0):
            if t+offset not in track:
                continue
            key = source+(':'+str(offset)+'s' if offset else ':rotated')
            other = visibility(track[t+offset],az if offset else az+180,el)
            row = counts[key]
            if not other:
                continue
            row['comparable'] += 1
            if centre == other:
                continue
            side = 'centre_clear' if centre==1 else 'alternative_clear'
            ids[key,side].add(sv)
            row[side+'_vehicles'] = len(ids[key,side])
            category = 'blank' if power is None else 'zero' if power==0 else 'at25' if power>=25 else 'weak'
            row[side+'_'+category] += 1
    return counts


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('day',type=date.fromisoformat)
    p.add_argument('line')
    p.add_argument('origin')
    p.add_argument('destination')
    p.add_argument('--service',required=True)
    p.add_argument('--profile',type=Path)
    p.add_argument('--sky',type=Path,required=True)
    p.add_argument('--probe',type=Path,required=True,help='sky_check executable with --exact')
    p.add_argument('--guard-s',type=int,default=10)
    p.add_argument('--shift-s',type=int,default=120)
    source = p.add_mutually_exclusive_group(required=True)
    source.add_argument('--final',type=Path,help='orbit_trial.py --export-final file')
    source.add_argument('--capture',type=Path,help='one local ride or FIELDLOG session folder')
    p.add_argument('--from-slot',type=int,default=0)
    p.add_argument('--departure-s',type=float,help='departure relative to the first record of the selected segment')
    args = p.parse_args()
    if args.guard_s<0 or args.shift_s<=0 or (args.final and (args.from_slot or args.departure_s is not None)):
        p.error('check guard, shift and capture options')
    book = ROOT/'travel.bin'
    speed = reader(book,args.profile) if args.profile else None
    options = [(plan,utc) for line in field_lines(book,ROOT/'swiss.bin') if line.path.title==args.line
               for plan in patterns(line,int(args.day.strftime('%Y%m%d')),args.origin,args.destination,speed)
               for label,utc in plan.services if label==args.service]
    if len(options)!=1:
        p.error('select one dated service and a pair of its calls')
    plan,utc = options[0]
    shifts = (-args.shift_s,args.shift_s)
    if args.capture:
        segment = next(segments(load(args.capture),args.from_slot),None)
        if segment is None or segment.start!=args.from_slot:
            p.error('select the first slot of a continuous recording')
        epochs,_ = packets(segment)
        dep = args.departure_s
        if dep is None:
            _,origin = clock_check(segment,epochs)
            if origin is None:
                p.error('supply --departure-s for this recording')
            dep = utc-origin
        if not isfinite(dep) or dep>max(segment.elapsed(r.ms) for r in segment.rows) or dep+plan.calls[-1][1]<0:
            p.error('check departure and recording interval')
        status = Counter()
        obs = list(observations(segment,epochs,dep,status))
        times = {v[0] for v in obs}
    else:
        times = range(0,plan.calls[-1][1]+1,CADENCE)
    track = horizons(plan,{t+s for t in times for s in (*shifts,0)},args.guard_s,args.probe,args.sky)
    if args.capture:
        result = dict(gsv=status, observed_directions=len(obs), comparisons=contrast(obs,track,shifts))
    else:
        result = opportunities(plan,track,args.final,shifts)
    print(json.dumps(result,indent=2,allow_nan=False))


if __name__ == '__main__':
    main()
