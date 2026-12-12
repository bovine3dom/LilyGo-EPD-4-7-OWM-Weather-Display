#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay live receiver signal changes against a dated railway. Work entirely offline."""
import argparse
from collections import Counter, defaultdict
from dataclasses import dataclass
from datetime import date, datetime
from pathlib import Path
from zoneinfo import ZoneInfo
from tunnel_windows import ROOT, SURFACE, TUNNEL, exposure, records, timetable, timeline

@dataclass(frozen=True)
class Shadow:
    # Brackets include intermediate readings. Both edges need observed reception on the open side.
    entry: tuple
    exit: tuple

class Detector:
    def __init__(self, max_step_ms=12000, strong_ms=10000):
        self.max_step_ms = max_step_ms
        self.strong_ms = strong_ms
        self.reset()

    def reset(self):
        self.wall = self.ms = self.zero = self.strong = self.weak = self.since = self.open_ms = None
        self.elapsed = 0
        self.kind = None

    def utc(self, ms):
        return self.zero + ms / 1000

    @property
    def entry(self):
        return tuple(self.utc(v) for v in self.open_ms) if self.open_ms is not None else None

    def feed(self, t, ms, kind):
        if kind == 'unknown': self.reset(); return None
        if self.ms is not None:
            step = (ms - self.ms) & 0xffffffff
            if step == 0 and 0 <= t - self.wall <= 12: return None
            # USB can deliver two samples in one read. Device elapsed time measures gaps and dwell.
            # The host supplies UTC. A large clock step, sleep or device gap starts a new baseline.
            if 0 < step <= self.max_step_ms and self.wall <= t and abs(t - self.utc(self.elapsed + step)) <= 12:
                self.elapsed += step
            else:
                self.reset()
        if self.zero is None: self.zero = t
        self.wall, self.ms = t, ms
        at = self.elapsed
        if self.kind != kind: self.kind, self.since = kind, at
        if kind == 'weak':
            self.weak = at
            if self.open_ms is None and self.strong is not None and self.since-self.strong <= 30000 and at-self.since >= 15000:
                self.open_ms = (self.strong, self.since)
        if kind == 'strong' and at-self.since >= self.strong_ms:
            self.strong = at
            if self.open_ms is not None:
                start, self.open_ms = self.open_ms, None
                if self.since-self.weak <= 30000 and self.since-start[1] <= 3600000:
                    return Shadow(tuple(self.utc(v) for v in start), (self.utc(self.weak),self.utc(self.since)))
        return None

def report(fields):
    n, cn, g, q = (int(fields[k]) for k in ('listed','cn','ge25','q'))
    if not (int(fields['groups'],16) and 0 <= g <= cn <= n and q in range(7)): return 'unknown'
    if (1 <= q <= 5 and cn >= 4) or (cn >= 4 and g >= 2): return 'strong'
    if q in (0,6) and cn <= 2: return 'weak'
    return 'middle'

def portals(spans):
    # Only complete tunnel intervals between two known, adjacent surface intervals.
    for (a,l,before),(lo,hi,state),(r,b,after) in zip(spans,spans[1:],spans[2:]):
        if before == after == SURFACE and state == TUNNEL and abs(l-lo)<.01 and abs(hi-r)<.01:
            yield lo,hi

def compatible(shadow, paths, margin):
    def near(t,bracket): return bracket[0]-margin <= t <= bracket[1]+margin
    return [(l,r) for l,r in paths if near(l,shadow.entry) and near(r,shadow.exit)]

def replay(lines,spans,guard):
    counts = defaultdict(Counter); events=[]; detector=Detector()
    for t,line in lines:
        if line.startswith(('POWER light sleep','GNSS supply requested=0','GPS source=','RFBOOT uart-open')):
            detector=Detector()
        if not line.startswith('RF ms='): continue  # Exclude dumps of the historical ring.
        fields=dict(token.split('=',1) for token in line.split()[1:] if '=' in token)
        try:
            state=report(fields); ms=int(fields['ms'])
            if not 0<=ms<=0xffffffff:raise ValueError('Receiver tick')
        except (ValueError, KeyError): detector=Detector(); continue
        hit=detector.feed(t,ms,state)
        if hit: events.append(hit)
        utc=detector.utc(detector.elapsed) if detector.zero is not None else t
        c=counts[exposure(spans,utc,guard)]
        if state=='unknown': c['unavailable']+=1; continue
        c['reports']+=1; c['zero listed']+=int(fields['listed'])==0; c['zero signals']+=int(fields['cn'])==0
        c['two or fewer signals']+=int(fields['cn'])<=2; c['measured fix']+=1<=int(fields['q'])<=5
    return counts,events,detector.entry

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('day',type=date.fromisoformat);p.add_argument('service')
    p.add_argument('serial_jsonl',type=Path);p.add_argument('--boot',required=True);p.add_argument('--line',action='append',default=[])
    p.add_argument('--delay-seconds',type=int,default=0);p.add_argument('--guard-seconds',type=int,default=60)
    p.add_argument('--book',type=Path,default=ROOT/'travel.bin');p.add_argument('--map',type=Path,default=ROOT/'swiss.bin')
    a=p.parse_args()
    if len(a.boot)!=8 or any(c not in '0123456789abcdef' for c in a.boot) or a.guard_seconds<0:p.error('Check the boot ID and guard')
    legs=timetable(a.book,a.map,a.day,a.service,a.line,a.delay_seconds)
    if not legs:p.error('No dated calls for that service and line')
    spans=timeline(legs);paths=list(portals(spans));clock=lambda t:datetime.fromtimestamp(t,ZoneInfo('Europe/Zurich')).strftime('%H:%M:%S')
    counts,events,open_end=replay(records(a.serial_jsonl,a.boot),spans,a.guard_seconds)
    if not counts:p.error('No live RF reports for this boot in this capture')
    for state,c in sorted(counts.items()):print(f'{state}:',dict(c))
    for e in events:
        duration=(round(e.exit[0]-e.entry[1]),round(e.exit[1]-e.entry[0]));pairs=compatible(e,paths,a.guard_seconds)
        print(f'{clock(e.entry[0])}..{clock(e.entry[1])} → {clock(e.exit[0])}..{clock(e.exit[1])}, '
              f'{duration[0]}–{duration[1]} s; {len(pairs)} compatible portal pair(s)',[(clock(l),clock(r)) for l,r in pairs])
    print(f'{len(events)} complete RF fades. Open fade:',clock(open_end[1]) if open_end else 'none')

if __name__=='__main__':main()
