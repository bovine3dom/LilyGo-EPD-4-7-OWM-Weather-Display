#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure dated passenger runs at European station points. Compare with track presence in the map."""
import argparse
from collections import Counter,defaultdict
import csv
from datetime import date
import gzip
import json
from math import cos,radians
from pathlib import Path
import subprocess
from check_planet_stations import ISLES,POINTS
from check_rail_tiles import run
WEEK='monday tuesday wednesday thursday friday saturday sunday'.split()
# Representative station entrances or platforms, WGS84 longitude then latitude.
SITES={
 'London Euston':ISLES['London Euston'],'Cardiff Central':ISLES['Cardiff Central'],'Edinburgh Waverley':ISLES['Edinburgh Waverley'],
 'Belfast Grand Central':ISLES['Belfast Grand Central'],'Dublin Connolly':ISLES['Dublin Connolly'],
 'Lisboa Oriente':(-9.0995,38.7679),'Madrid Atocha':POINTS['Madrid Atocha'],'Barcelona Sants':(2.1401,41.3790),
 'Paris Gare de Lyon':POINTS['Paris Gare de Lyon'],'Nice-Ville':POINTS['Nice Ville'],'Bruxelles Midi':(4.3365,50.8355),
 'Amsterdam Centraal':POINTS['Amsterdam Centraal'],'Luxembourg':(6.1341,49.5990),'Zürich HB':POINTS['Zürich'],
 'Genova Piazza Principe':POINTS['Genova PP'],'Milano Centrale':POINTS['Milano Centrale'],'Berlin Hbf':POINTS['Berlin Hbf'],
 'Wien Hbf':POINTS['Wien Hbf'],'Praha hl.n.':POINTS['Praha hl.n.'],'Warszawa Centralna':POINTS['Warszawa Centralna'],
 'Bratislava hl.st.':(17.1060,48.1583),'Budapest Keleti':(19.0834,47.5003),'Ljubljana':(14.5143,46.0584),
 'Zagreb Glavni kolodvor':(15.9792,45.8049),'Beograd Centar':(20.4535,44.7933),'Sarajevo':(18.3980,43.8592),
 'Skopje':(21.4453,41.9908),'Sofia Central':(23.3214,42.7117),'București Nord':(26.0740,44.4466),
 'Athína':(23.7205,37.9924),'Thessaloniki':(22.9300,40.6432),'Halkalı':(28.7680,41.0180),
 'København H':(12.5646,55.6727),'Oslo S':POINTS['Oslo S'],'Stockholm Central':POINTS['Stockholm Central'],
 'Helsinki Central':(24.9414,60.1720),'Tallinn Balti jaam':(24.7372,59.4400),'Rīga Centrālā':(24.1203,56.9461),
 'Vilnius':(25.2844,54.6702),'Kyiv-Pasazhyrskyi':(30.4883,50.4405),'Lviv':(23.9943,49.8391),'Chișinău':(28.8585,47.0112)}

def check(region,probe,card,key):
    days=[date.fromisoformat(d) for d in ('2026-12-10','2026-12-13','2027-07-04')]
    with gzip.open(region/'places.json.gz','rt') as f:raw=json.load(f)
    near=defaultdict(set);platforms={};members=defaultdict(set)
    shapes=[(site,x,y,(111320*cos(radians(y)))**2) for site,(x,y) in SITES.items()]
    for p,(parent,y,x) in raw['platforms'].items():
        platforms[int(p)]=parent
        for site,u,v,m in shapes:
            if (x/1e5-u)**2*m+((y/1e5-v)*111320)**2<=450**2:near[parent].add(site);members[site].add(parent)
    local={p:near[par] for p,par in platforms.items() if par in near};counts=defaultdict(Counter)
    with gzip.open(region/'runs.jsonl.gz','rt') as f:
        for line in f:
            _,_,cal,calls=json.loads(line);sites=set()
            for p,_,_,flags,_ in calls:
                if flags!=5 and p in local:sites.update(local[p])
            for site in sites:counts[site][cal]+=1
    want={c for sites in counts.values() for c in sites};active=defaultdict(set);keys=[d.strftime('%Y%m%d') for d in days]
    for filename in ('calendar','calendar_dates'):
        path=region/(filename+'.txt')
        if not path.exists():continue
        with path.open(newline='') as f:
            for r in csv.DictReader(f):
                c=int(r['service_id'])
                if c not in want:continue
                for d,k in zip(days,keys):
                    if filename=='calendar':
                        if r['start_date']<=k<=r['end_date'] and r[WEEK[d.weekday()]]=='1':active[c].add(d)
                    elif r['date']==k:
                        if r['exception_type']=='1':active[c].add(d)
                        elif r['exception_type']=='2':active[c].discard(d)
                        else:raise ValueError('Unknown calendar exception')
    rows=[]
    for site,(x,y) in SITES.items():
        # A visual 1500 m square. Its edges can include several track types and nearby parallel lines.
        dx=750/111320/cos(radians(y));dy=750/111320;b=[round(v*1e5) for v in (x-dx,y-dy,x+dx,y+dy)]
        view=run(probe,card,key,b,dump=False)
        if view['status']!='ok':raise ValueError(site+': '+view['status'])
        rows.append(dict(site=site,lon=x,lat=y,source_parents_within_450m=sorted(raw['names'][p] for p in members[site]),
                         runs_by_service_day=[sum(n for cal,n in counts[site].items() if d in active[cal]) for d in days],
                         map_pairs_in_1500m_square=view['emitted']))
    return dict(timetable_edition=json.loads((region/'region.json').read_text())['edition'],map_source_sha256=key,station_radius_m=450,
                dates=[d.isoformat() for d in days],sampled_stations=len(rows),
                stations_with_dated_runs=[sum(bool(r['runs_by_service_day'][i]) for r in rows) for i in range(len(days))],
                stations_with_map_pairs=sum(bool(r['map_pairs_in_1500m_square']) for r in rows),stations=rows)
if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__)
    for n in ('region','probe','map'):a.add_argument(n,type=Path)
    a.add_argument('map_source_sha256');p=a.parse_args();print(json.dumps(check(p.region,p.probe,p.map,p.map_source_sha256),indent=2,ensure_ascii=False))
