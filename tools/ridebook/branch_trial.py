#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare alternate paths between two calls. Build each route before opening the private log."""
import argparse
from bisect import bisect_left
from collections import Counter
from dataclasses import dataclass
from datetime import date
import heapq
import json
from itertools import permutations
from math import dist, inf
from pathlib import Path
import pickle
from statistics import median

from acquisition import load, rf_level, segments
from field_alignment import RailPath
from line_pace import ROOT, compress, edge_limits, profile
from shadow_match import field_lines
from sky_trace import split
from tunnel_windows import SURFACE, TUNNEL, combine, intervals, structures
from corridor import xy


@dataclass
class Leg:
    path: RailPath
    start: float
    end: float
    utc: int
    duration: int


def select(line, day, service, origin, destination):
    found = set()
    for mask,base,first,nm,count in line.runs:
        if line.text(nm) != service:
            continue
        calls = line.calls[first:first+count]
        for (i,f,_,dep),(j,g,arr,_) in zip(calls,calls[1:]):
            a,b = line.stops[i],line.stops[j]
            if ((f|g)&3 or arr<=dep or a[1]==b[1] or
                    (line.text(a[-1]),line.text(b[-1])) != (origin,destination)):
                continue
            for k,(zero,service_date) in enumerate(line.days):
                if service_date==day and mask>>k&1:
                    found.add((a[1],b[1],zero+base+dep,arr-dep))
    if len(found)!=1:
        raise ValueError('select two consecutive, measured calls of one dated service')
    return Leg(line.path,*found.pop())


def search(graph, rates, starts, ends, covered=lambda p:False):
    """Minimise running cost. Keep the incoming edge to rule out a reversal at a switch."""
    previous, costs, queue = {}, {}, []
    for n,offset in starts.items():
        state = (n,n)
        costs[state] = offset/10
        heapq.heappush(queue,(costs[state],state))
    terminal, best = None, inf
    while queue:
        cost,state = heapq.heappop(queue)
        if cost>=best:
            break
        if cost!=costs[state]:
            continue
        last,n = state
        if n in ends:
            total = cost+ends[n]/10
            if total<best:
                terminal,best = state,total
            continue
        a,b = graph.pos[last],graph.pos[n]
        for k,metres in graph.adj[n]:
            c = graph.pos[k]
            if c==b or (b[0]-a[0])*(c[0]-b[0]) + (b[1]-a[1])*(c[1]-b[1]) < 0:
                continue
            limit = rates.get((b,c)) or 80
            # This cost proposes another corridor. Its penalty stays out of the running clock.
            trial = cost+3.6*metres/limit*(1.5 if covered(c) else 1)
            key = n,k
            if trial<costs.get(key,inf):
                previous[key],costs[key] = state,trial
                heapq.heappush(queue,(trial,key))
    result = []
    while terminal is not None:
        result.append(graph.pos[terminal[1]])
        terminal = previous.get(terminal)
    return list(reversed(result))


def stretch(leg):
    """Keep only the part of the stored line between these two calls, in travel order."""
    p = leg.path
    lo,hi = sorted((leg.start,leg.end))
    points = [xy(*p.point(lo))]+[v for v,s in zip(p.xy,p.d) if lo<s<hi]+[xy(*p.point(hi))]
    return points if leg.start<leg.end else points[::-1]


def candidate(name, points, leg):
    seq = []
    for x,y in points:
        if not seq:
            seq.append((x,y,0.))
        elif (x,y)!=seq[-1][:2]:
            seq.append((x,y,seq[-1][2]+dist((x,y),seq[-1][:2])))
    path = RailPath(name,seq)
    return Leg(path,0,path.d[-1],leg.utc,leg.duration)


def options(graph, rates, leg):
    from field_book import Spine
    yield leg
    start,end = [graph.near(leg.path.point(s)) for s in (leg.start,leg.end)]
    known = [Spine(stretch(leg))]
    def near(p):
        return any(s.near(p) is not None for s in known)
    for name in ('fast','alternate'):
        points = search(graph,rates,start,end,near if name=='alternate' else lambda _:False)
        if len(points)<2:
            continue
        # A few neighbouring points in the station fan do not constitute a new branch.
        novel = sum(dist(a,b) for a,b in zip(points,points[1:]) if not near(a) and not near(b))
        if novel>=1000:
            known.append(Spine(points))
            yield candidate(name,points,leg)


def timing(leg,rates):
    return profile(compress(leg.path,rates),leg.start,leg.end,leg.duration)


def residual(p, points):
    best,offset = inf,None
    for a,b in zip(points,points[1:]):
        x,y = b[0]-a[0],b[1]-a[1]
        sq = x*x+y*y
        if not sq:
            continue
        t = min(1,max(0,((p[0]-a[0])*x+(p[1]-a[1])*y)/sq))
        delta = (p[0]-a[0]-x*t,p[1]-a[1]-y*t)
        error = dist(delta,(0,0))
        if error<best:
            best,offset = error,delta
    return best,offset


def lateral(p, points):
    return residual(p,points)[0]


def offset_trial(points, groups):
    """Freeze a single cross-track translation. Score its persistence only on subsequent fixes."""
    if not groups:
        return None
    start = groups[0][0][0]
    train = []
    for t,p,v in groups[0]:
        if t-start>=60 or (train and t-train[-1][0]>16) or v is None or v<8:
            break
        train.append((t,p))
    result = dict(training_fixes=len(train))
    if len(train)<4 or dist(train[0][1],train[-1][1])<80:
        return dict(result,status='insufficient motion')
    offsets = [residual(p,points) for _,p in train]
    if any(d>400 for d,_ in offsets):
        return dict(result,status='outside search')
    bias = tuple(map(median,zip(*(v for _,v in offsets))))
    scatter = max(dist(v,bias) for _,v in offsets)
    size = dist(bias,(0,0))
    result.update(magnitude_m=round(size,1),worst_scatter_m=round(scatter,1))
    if size<45 or scatter>45:
        return dict(result,status='small or inconsistent offset')
    # This diagnostic can check continuity across a restart on the same supplied leg.
    # Limit the test to the next ten minutes and include the close returns that break the model.
    end = train[-1][0]
    later = [p for g in groups for t,p,_ in g if end<t<=end+600]
    if not later:
        return dict(result,status='awaiting later fixes')
    raw = [lateral(p,points) for p in later]
    trial = [lateral((x-bias[0],y-bias[1]),points) for x,y in later]
    return dict(result,status='scored',later_fixes=len(later),worse=sum(t>r for r,t in zip(raw,trial)),
                original_median_m=round(median(raw),1),translated_median_m=round(median(trial),1),
                original_under_50m=sum(d<50 for d in raw),translated_under_50m=sum(d<50 for d in trial))


def batches(data,leg,delay,first):
    for segment in segments(data,first):
        group = []
        for r in segment.rows:
            if r.kind in (4,5,12,13):
                if group:
                    yield group
                group = []
            if r.kind!=1 or not r.utc:
                continue
            t = r.utc-leg.utc-delay
            if not 0<=t<=leg.duration:
                continue
            if group and t<=group[-1][0]:
                yield group
                group = []
            group.append((t,(r.x_m,r.y_m),r.measured_dmps/10 if r.measured_dmps>=0 else None))
        if group:
            yield group


def comparison(leg,pace,groups):
    """Score only receiver measurements. Each forecast uses a supplied delay and the two station calls."""
    def along(t,shaped):
        chain = pace.chain(t) if shaped else leg.start+(leg.end-leg.start)*t/leg.duration
        return xy(*leg.path.point(chain))
    def speed(t,shaped):
        if not shaped:
            return abs(leg.end-leg.start)/leg.duration
        left,right = max(0,t-1),min(leg.duration,t+1)
        return abs(pace.chain(right)-pace.chain(left))/(right-left)
    def mid(values):
        return round(median(values),1) if values else None
    samples = [v for group in groups for v in group]
    points = stretch(leg)
    gaps = [lateral(p,points) for _,p,_ in samples]
    out = dict(length_m=round(abs(leg.end-leg.start)),known_pct=round(100*pace.known,1),
               unscaled_s=round(leg.duration/pace.stretch),within_300m=sum(d<=300 for d in gaps),
               offset_trial=offset_trial(points,groups),
               median_lateral_m=mid(gaps),max_lateral_m=round(max(gaps),1) if gaps else None)
    for shaped,key in ((False,'uniform'),(True,'profile')):
        errors = [dist(p,along(t,shaped)) for t,p,_ in samples]
        speeds = [abs(v-speed(t,shaped)) for t,_,v in samples if v is not None]
        stats = dict(median_position_m=mid(errors),median_speed_mps=mid(speeds))
        # A constant receiver offset cancels in a displacement. Keep one pair per interval per block.
        for horizon in (30,120):
            delta = []
            for group in groups:
                times = [t for t,_,_ in group]
                i = 0
                while i<len(group):
                    t,p,_ = group[i]
                    j = bisect_left(times,t+horizon)
                    if j==len(group):
                        break
                    u,q,_ = group[j]
                    if u-t>horizon+3:
                        i += 1
                        continue
                    a,b = along(t,shaped),along(u,shaped)
                    delta.append(dist((q[0]-p[0],q[1]-p[1]),(b[0]-a[0],b[1]-a[1])))
                    i = j
            stats[f'motion_{horizon}s'] = dict(pairs=len(delta),median_error_m=mid(delta))
        out[key] = stats
    return out


def consensus(leg,pace,edges):
    """Retain a tunnel or open track only where the two clocks agree."""
    return combine([intervals(leg.path,leg.start,leg.end,0,leg.duration,edges,clock)
                    for clock in (None,lambda *_:pace)])


def contrasts(paths,guard,data,first,departure):
    """Test receiver evidence only where both paths have definite and opposite predictions."""
    if guard<0:
        raise ValueError('use a positive margin or zero')
    rows = [(r.utc-departure,r) for block in segments(data,first) for r in block.rows
            if r.kind in (1,2) and r.utc]
    result = []
    for covered,open_air in permutations(paths,2):
        windows = []
        for l,r,k in paths[covered]:
            if k!=TUNNEL:
                continue
            for a,b,state in paths[open_air]:
                start,end = max(l,a)+guard,min(r,b)-guard
                if state!=SURFACE or end<=start:
                    continue
                counts = Counter()
                for t,s in rows:
                    if not start<=t<end:
                        continue
                    if s.kind==1:
                        counts['fixes'] += 1
                        continue
                    counts[rf_level(s)] += 1
                    parts = split(s,t)
                    if parts:
                        counts['gp_positive' if parts.gp else 'gp_zero'] += 1
                windows.append(dict(begin_s=round(start,1),end_s=round(end,1),evidence=counts))
        if windows:
            result.append(dict(tunnel=covered,surface=open_air,windows=windows))
    return result


def network(cache,narrow):
    from field_book import Rails
    # Use the same trusted local intermediate as field_book.build. Graph adjacency uses node IDs.
    with (cache/'journey/network.pickle').open('rb') as f:
        pos,edges = pickle.load(f)
    graph = Rails(pos,edges,narrow)
    want = {(pos[k],pos[n]) for k,items in graph.adj.items() for n,_ in items}
    rates = edge_limits(want,[cache/'national/rail.osm.pbf',cache/'journey/riviera-rail.osm.pbf'])
    return graph,rates


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cache',type=Path,help='trusted local field map build directory')
    parser.add_argument('day',type=date.fromisoformat)
    parser.add_argument('line')
    parser.add_argument('origin')
    parser.add_argument('destination')
    parser.add_argument('--service',required=True)
    parser.add_argument('--capture',type=Path)
    parser.add_argument('--delay-s',type=int,default=0)
    parser.add_argument('--guard-s',type=int,default=10,help='minimum clearance from a predicted boundary')
    parser.add_argument('--from-slot',type=int,default=0)
    a = parser.parse_args()
    if a.guard_s<0 or (not a.capture and (a.from_slot or a.delay_s)):
        parser.error('check guard and recording options')
    from field_lines import NARROW
    line = next((p for p in field_lines(ROOT/'travel.bin',ROOT/'swiss.bin') if p.path.title==a.line),None)
    if line is None:
        parser.error('select a field section')
    leg = select(line,int(a.day.strftime('%Y%m%d')),a.service,a.origin,a.destination)
    graph,rates = network(a.cache,a.line in NARROW)
    routes = {('book' if p is leg else p.path.title):(p,timing(p,rates)) for p in options(graph,rates,leg)}
    edges = structures(ROOT/'swiss.bin')
    spans = {key:consensus(p,q,edges) for key,(p,q) in routes.items()}
    data = load(a.capture) if a.capture else b''
    groups = list(batches(data,leg,a.delay_s,a.from_slot))
    print(json.dumps(dict(duration_s=leg.duration,blocks=len(groups),observations=sum(map(len,groups)),
                          with_speed=sum(v is not None for g in groups for _,_,v in g),
                          contrasts=contrasts(spans,a.guard_s,data,a.from_slot,leg.utc+a.delay_s),
                          paths={key:comparison(p,q,groups) for key,(p,q) in routes.items()}),indent=2,allow_nan=False))


if __name__=='__main__':
    main()
