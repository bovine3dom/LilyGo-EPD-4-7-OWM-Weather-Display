#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the portable RF matcher on a British GTFS edition and connected OSM rail, offline."""
import argparse
from collections import defaultdict
import csv
from datetime import date,datetime,time
from heapq import heappop,heappush
from io import TextIOWrapper
from itertools import groupby
import json
from math import cos,hypot,radians,inf
from pathlib import Path
import sys
from zipfile import ZipFile
from zoneinfo import ZoneInfo
ROOT=Path(__file__).resolve().parents[1];sys.path[:0]=[str(ROOT/'tools/ridebook'),str(ROOT/'tools/field_atlas')]
from rail_spool import EDGE
from shadow_match import Clock,catalogue,preference,rank
from rail_shadows import portals,replay,SURFACE,TUNNEL

# Station IDs constrain a reference path through the Hope Valley. The scorer sees only timed portal pairs.
WAY=['910GSHEFFLD','910GDORE','910GGRNDLFD','910GHATHRSG','910GBAMFORD','910GHOPD','910GEDALE','910GCHNLY']

def feed(src,day):
    ds=day.strftime('%Y%m%d');weekday=('monday','tuesday','wednesday','thursday','friday','saturday','sunday')[day.weekday()]
    with ZipFile(src) as z:
        def read(name):
            with z.open(name+'.txt') as f:yield from csv.DictReader(TextIOWrapper(f,encoding='utf-8-sig',newline=''))
        active={r['service_id'] for r in read('calendar') if r[weekday]=='1' and r['start_date']<=ds<=r['end_date']}
        for r in read('calendar_dates'):
            if r['date']==ds:(active.add if r['exception_type']=='1' else active.discard)(r['service_id'])
        rail={r['route_id'] for r in read('routes') if r['route_type']=='2' or 100<=int(r['route_type'])<=117}
        trips={r['trip_id']:r['trip_short_name'] for r in read('trips') if r['service_id'] in active and r['route_id'] in rail}
        names={};aliases={}
        for r in read('stops'):
            i=r['stop_id'];p=r['parent_station'] or i
            if p in WAY:aliases[i]=p;names[p]=(float(r['stop_lon']),float(r['stop_lat']))
        if set(names)!=set(WAY):raise ValueError('Missing Hope Valley station')
        calls=defaultdict(list);last_seq={}
        # Keep every train that departs from the anchor, including trains on other lines.
        with z.open('stop_times.txt') as f:
            rows=csv.reader(TextIOWrapper(f,encoding='utf-8-sig',newline=''));head=next(rows)
            it,si,ar,de,tp,sq=[head.index(k) for k in ('trip_id','stop_id','arrival_time','departure_time','timepoint','stop_sequence')]
            for r in rows:
                trip=r[it]
                if trip not in trips:continue
                idx=int(r[sq]);last_seq[trip]=max(last_seq.get(trip,-1),idx);p=aliases.get(r[si])
                if p:calls[trip].append((idx,p,r[ar],r[de],r[tp]!='0'))
        schedules=[]
        def sec(t):h,m,s=map(int,t.split(':'));return (60*h+m)*60+s
        # GTFS service times are elapsed seconds relative to local noon minus 12 hours.
        zero=int(datetime.combine(day,time(12),ZoneInfo('Europe/London')).timestamp())-43200
        for trip,rows in calls.items():
            rows.sort();places=[r[1] for r in rows]
            if WAY[0] not in places:continue
            a=places.index(WAY[0]);seq=rows[a:]
            if last_seq[trip]<=seq[0][0] or not seq[0][3]:continue
            if WAY[-1] in (r[1] for r in seq):seq=seq[:next(i for i,r in enumerate(seq) if r[1]==WAY[-1])+1]
            if any(not ar or not de for _,_,ar,de,_ in seq):
                order,s,arrival,departure,ok=seq[0]
                seq=[(order,s,arrival or departure,departure,ok)] # anchor only; route times incomplete
            schedules.append((trip,trips[trip],[(s,zero+sec(ar),zero+sec(de),ok) for _,s,ar,de,ok in seq]))
    return names,sorted(schedules,key=lambda r:r[2][0][2])

def railway(file,names):
    low=min(x for x,y in names.values())-.025;high=max(x for x,y in names.values())+.025
    south=min(y for x,y in names.values())-.025;north=max(y for x,y in names.values())+.025
    X=111320*cos(radians((north+south)/2));Y=111132;pos={};adj=defaultdict(list)
    with file.open('rb') as f:
        while data:=f.read(EDGE.size*32768):
            for a,b,x,y,u,v,flag in EDGE.iter_unpack(data):
                x,y,u,v=x/1e5,y/1e5,u/1e5,v/1e5
                if flag&7 or not(low<=x<=high and south<=y<=north and low<=u<=high and south<=v<=north):continue
                pos[a]=x*X,y*Y;pos[b]=u*X,v*Y;ds=hypot((u-x)*X,(v-y)*Y)
                adj[a].append((b,ds,flag));adj[b].append((a,ds,flag))
    def gates(key):
        x,y=names[key];near=sorted((hypot(px-x*X,py-y*Y),k) for k,(px,py) in pos.items());assert near[0][0]<160
        return {k:d for d,k in near if d<near[0][0]+60}
    stamps={WAY[0]:0.};edges=[];node=None;chain=0
    for a,b in zip(WAY,WAY[1:]):
        cost=gates(a) if node is None else {node:0};ends=gates(b);heap=sorted((v,k) for k,v in cost.items());prev={};win=None
        while heap:
            d,k=heappop(heap)
            if d!=cost[k]:continue
            if k in ends:win=k;break
            for u,ds,flag in adj[k]:
                nd=d+ds+(25 if flag&32 else 0)
                if nd<cost.get(u,inf):cost[u]=nd;prev[u]=(k,ds,flag);heappush(heap,(nd,u))
        if win is None:raise ValueError('Disconnected railway at '+b)
        node=win;leg=[]
        while win in prev:win,ds,flag=prev[win];leg.append((ds,flag))
        for ds,flag in reversed(leg):edges.append((chain,chain+ds,TUNNEL if flag&8 else SURFACE));chain+=ds
        stamps[b]=chain
    spans=[]
    for state,grp in groupby(edges,key=lambda r:r[2]):
        g=list(grp);spans.append((g[0][0],g[-1][1],state))
    pairs=[p for p in portals(spans) if p[1]-p[0]>2000];assert len(pairs)==2
    # Totley is 6,230 yards; Cowburn is 3,702 yards. Allow for portal geometry and projection.
    for (a,b),yards in zip(pairs,(6230,3702)):assert abs((b-a)-yards*.9144)<100
    return stamps,pairs

def check(gtfs,spool,day):
    names,trains=feed(gtfs,day);stamps,bores=railway(spool,names);tested=ties=prefs=same=0;example=None
    for target,label,calls in trains:
        if not all(any(s==w for s,*_ in calls) for w in WAY):continue
        anchor=calls[0][2]+180;packed=[]
        # Exercise a 90-min late window: two hourly stopping services can both fit a departure observation.
        for trip,name,seq in trains:
            lag=anchor-seq[0][2]
            if not -480<=lag<=5400:continue
            known=all(any(w==s for s,*_ in seq) for w in WAY) and all(ok for _,_,_,ok in seq)
            known=known and all(stamps[a[0]]<stamps[b[0]] for a,b in zip(seq,seq[1:]))
            pairs=[]
            if known:
                q=Clock([(stamps[s],a,d,0) for s,a,d,_ in seq]);pairs=[(q.times(a)[0],q.times(b)[1]) for a,b in bores]
            packed.append(dict(id=trip,label=name,line='Hope Valley' if known else 'Unknown path from Sheffield',measured_delay_s=lag,portal_pairs_utc=pairs,
                               known_utc=[(seq[0][2],seq[-1][1])] if known else []))
        if len(packed)<2:continue
        _,cs=catalogue(dict(format='rail-shadows-1',fix_utc=anchor,candidates=packed))
        truth=next(c for c in cs if c.key==(target,))
        if len(truth.pairs)!=2:continue
        reports=[]
        for t in range(int(truth.pairs[0][0])-45,int(truth.pairs[-1][1])+50,5):
            weak=any(l+3<=t<r-4 for l,r in truth.pairs)
            reports.append((t,'RF ms=%d listed=16 cn=%d ge25=%d groups=01 q=0'%((t-anchor)*1000,1 if weak else 6,1 if weak else 4)))
        _,events,_=replay(reports,[],0);rows=rank(events,cs);pre=preference(rows,len(events));assert len(events)==2
        assert next(r for r in rows if r.candidate.key==(target,)).score.hits==2 and pre in (None,(target,))
        explanations=sum(r.score.hits==2 for r in rows);covered=sum(r.covered==2 for r in rows)
        tested+=1;ties+=pre is None;prefs+=pre is not None;same+=explanations>1
        if example is None or explanations>example['with_two_pairs']:
            example=dict(label=label,eligible=len(rows),covered=covered,with_two_pairs=explanations,preferred=pre is not None)
    assert tested>0 and same>0
    return dict(service_date=day.isoformat(),source='Planar Network GB GTFS + Geofabrik Britain and Ireland rail, December 2026',
                section='Sheffield to Chinley through all eight control stations',bore_lengths_m=[round(b-a) for a,b in bores],
                dated_sheffield_departures=len(trains),synthetic_two_fade_tests=tested,preferences=prefs,abstentions=ties,
                tests_with_multiple_explanations=same,example=example)
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('gtfs',type=Path);p.add_argument('edges',type=Path);p.add_argument('date',type=date.fromisoformat)
    a=p.parse_args();print(json.dumps(check(a.gtfs,a.edges,a.date),indent=2))
