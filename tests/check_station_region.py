#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare a real card pack with a brute-force search of the extracted GTFS calls and calendar tables."""
import argparse
from collections import Counter, defaultdict, namedtuple
import csv
from datetime import date, datetime, timedelta, timezone
from itertools import product
import gzip
import json
from math import cos,radians
from pathlib import Path
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/ridebook'))
from field_lines import SITES
from planet_link_budget import first_key, key

STATIONS=('Zürich','Basel','Bern','Olten','Luzern','Arth-Goldau','Davos Platz','Lugano','Chiasso','Como S Giovanni',
          'Monza','Milano Centrale','Genova PP','Savona','Ventimiglia','Nice Ville')
Call=namedtuple('Call','vehicle section calendar ordinal arr dep label here onward next_arr')
EPOCH=date(1970,1,1)
def iso(t):return datetime.fromtimestamp(t,timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')
def zero(d):return (d-EPOCH).days*86400
def utc(t):return int(datetime.fromisoformat(t.replace('Z','+00:00')).timestamp())

def sources(region,points=None):
    points={s:SITES[s] for s in STATIONS} if points is None else points
    with gzip.open(region/'places.json.gz','rt') as f:raw=json.load(f)
    # Use platform coordinates then the exported station parent, independently of the card tile index.
    members=defaultdict(set);where={};names=raw['names']
    for k,(parent,y,x) in raw['platforms'].items():
        where[int(k)]=parent
        for station,(lon,lat) in points.items():
            if ((x/1e5-lon)*111320*cos(radians(lat)))**2+((y/1e5-lat)*111320)**2<=450**2:members[parent].add(station)
    by=defaultdict(list);only=set();through=[]
    with gzip.open(region/'runs.jsonl.gz','rt') as f:
        for line in f:
            v,seg,cal,calls=json.loads(line);matched={}
            for i,(p,a,d,flags,name) in enumerate(calls):
                if flags==5:continue
                parent=where[p]
                if parent not in members:continue
                nxt=next((x for x in calls[i+1:] if x[3]!=5),None)
                rec=Call(v,seg,cal,i,a,d,name,names[parent],names[where[nxt[0]]] if nxt else None,nxt[1] if nxt else None)
                only.add(cal)
                for place in members[parent]:by[place].append(rec);matched[place]=rec
            if 'Chiasso' in matched and 'Como S Giovanni' in matched and matched['Chiasso'].ordinal<matched['Como S Giovanni'].ordinal:
                through.append(matched)
    # Evaluate individual dates directly from the source weekday columns and exception rows.
    base={};changes=defaultdict(dict)
    if (region/'calendar.txt').exists():
        with (region/'calendar.txt').open(newline='') as f:
            for r in csv.DictReader(f):
                k=int(r['service_id'])
                if k in only:base[k]=r
    if (region/'calendar_dates.txt').exists():
        with (region/'calendar_dates.txt').open(newline='') as f:
            for r in csv.DictReader(f):
                k=int(r['service_id'])
                if k in only:changes[k][r['date']]=int(r['exception_type'])
    def active(k,d):
        day=d.strftime('%Y%m%d');exception=changes[k].get(day)
        if exception:return exception==1
        row=base.get(k)
        return bool(row and row['start_date']<=day<=row['end_date'] and row[['monday','tuesday','wednesday','thursday','friday','saturday','sunday'][d.weekday()]]=='1')
    return by,active,through

def reference(by,active,observations,early,late):
    sets=[]
    for site,when,mode in observations:
        t=utc(when);matches=defaultdict(list)
        for c in by[site]:
            first=c.dep if mode=='dep' else c.arr
            last=c.arr if mode=='arr' else c.dep
            # A service day can precede the observation by several nights.
            for service_day in range((t-last-late+86399)//86400,(t-first+early)//86400+1):
                day=EPOCH+timedelta(days=service_day);local=t-service_day*86400
                expected=c.arr if mode=='arr' else c.dep if mode=='dep' else max(c.arr,min(c.dep,local))
                delta=local-expected
                if -early<=delta<=late and active(c.calendar,day):matches[c.vehicle,c.section,day].append((c,delta))
        sets.append(matches)
    result=[]
    for k in set.intersection(*(set(s) for s in sets)):
        alternatives=[]
        for path in product(*(s[k] for s in sets)):
            if any(a[0].ordinal>b[0].ordinal or (a[0].ordinal==b[0].ordinal and (observations[i][2]=='dep' or observations[i+1][2]=='arr'))
                   for i,(a,b) in enumerate(zip(path,path[1:]))):continue
            cost=sum(abs(d) for _,d in path)+2*sum(abs(a[1]-b[1]) for a,b in zip(path,path[1:]))
            alternatives.append((cost,path[-1]))
        if not alternatives:continue
        score=min(x[0] for x in alternatives);best={c.ordinal:(c,delta) for n,(c,delta) in alternatives if n==score}
        result.append((score,k,best))
    result.sort(key=lambda i:i[:2]);return result

def coverage(by,active):
    # Count distinct source runs whose original service day is the requested date. A loop counts once.
    dates=[date.fromisoformat(d) for d in ('2026-12-06','2026-12-10','2026-12-13','2026-12-20','2027-07-04','2027-10-14')]
    result={}
    for place in STATIONS:
        runs={(c.vehicle,c.section,c.calendar) for c in by[place]}
        counts=Counter(k for _,_,k in runs)
        result[place]={d.isoformat():sum(n for k,n in counts.items() if active(k,d)) for d in dates}
    return result

def original_trip(src,c):
    # Check the displayed times against the original planet stop_times group (separate from the regional intermediate).
    path=src/'stop_times.txt';st=(c.vehicle,c.section)
    with path.open('rb') as f:
        f.readline();p=first_key(f,f.tell(),path.stat().st_size,st);f.seek(p)
        groups=[]
        while line:=f.readline():
            r=next(csv.reader([line.decode()]));v,s=key(r[0].encode())
            if v!=c.vehicle:break
            if s+int(r[4])==c.section+c.ordinal:groups.append(r)
        assert groups
        def sec(t):
            h,m,s=map(int,t.split(':'));return h*3600+m*60+s
        assert min(sec(r[1]) for r in groups)==c.arr and max(sec(r[2]) for r in groups)==c.dep

def check(args):
    m=json.loads((args.region/'region.json').read_text())
    by,active,through=sources(args.region)
    specs=[(s,[(s,t,'present')]) for s,t in (
        ('Zürich','2026-12-10T12:05:00Z'),('Olten','2026-12-10T13:00:00Z'),('Bern','2026-12-10T13:00:00Z'),
        ('Basel','2026-12-10T16:30:00Z'),('Luzern','2026-12-10T15:00:00Z'),('Arth-Goldau','2026-12-10T16:30:00Z'),
        ('Davos Platz','2026-12-12T10:00:00Z'),('Chiasso','2026-12-13T10:00:00Z'),('Milano Centrale','2026-12-13T12:00:00Z'),
        ('Genova PP','2026-12-13T11:00:00Z'),('Ventimiglia','2026-12-13T13:00:00Z'),('Nice Ville','2026-12-13T14:00:00Z'),
        ('Olten','2026-10-25T01:03:00Z'),('Zürich','2027-03-28T01:03:00Z'))]
    chosen=None
    for d in (date(2026,12,13),date(2026,12,10),date(2026,12,6)):
        candidates=[k for k in through if active(k['Chiasso'].calendar,d) and 'Lugano' in k and
                    k['Lugano'].ordinal<k['Chiasso'].ordinal and ('RE' in k['Chiasso'].label or 'S' in k['Chiasso'].label)]
        if candidates:
            chosen=min(candidates,key=lambda k:abs(k['Chiasso'].arr-10*3600));break
    if chosen:
        journey=[(s,iso(zero(d)+chosen[s].arr+7*60),'arr') for s in ('Lugano','Chiasso','Como S Giovanni')]
        specs+=[('cross-border latest',journey[-1:]),('cross-border two stops',journey[-2:]),('cross-border history',journey)]
        if args.source:original_trip(args.source,chosen['Chiasso']);original_trip(args.source,chosen['Como S Giovanni'])
    report=[];totals=0
    for name,obs in specs:
        early,late=300,900;ref=reference(by,active,obs,early,late)
        def run(exe,file,option=None):
            cmd=[str(exe),str(file),m['edition'],'450',str(early),str(late)]
            for s,t,mode in obs:
                x,y=SITES[s];cmd.extend([str(y),str(x),t,mode])
            if option:cmd.append(option)
            return json.loads(subprocess.check_output(cmd))
        a=run(args.exe,args.file,'--all');assert a['status']=='ok' and a['total']==len(ref),(name,a,[(v,k) for v,k,_ in ref])
        assert len(a['candidates'])==len(ref)
        for r,(score,(v,seg,d),choices) in zip(a['candidates'],ref):
            assert (r['vehicle'],r['section'],r['service_day'],r['score'])==(v,seg,d.isoformat(),score)
            if len(choices)>1:assert r['occurrence'] is None;continue
            c,delta=next(iter(choices.values()))
            assert (r['call'],r['label'],r['station'],r['delta_s'],r['next'],r['next_arrival_utc'])==(c.ordinal,c.label,c.here,delta,c.onward,iso(zero(d)+c.next_arr) if c.onward else None)
        first=run(args.exe,args.file);row=dict(name=name,evidence=obs,possible=len(ref),search_reads=first['search_reads'],detail_reads=first['detail_reads'])
        top=run(args.exe,args.file,'--top')
        assert top['candidates']==first['candidates'][:1] and top['total']==first['total']
        row['suggestion_reads']=top['detail_reads']
        if chosen and name.startswith('cross-border'):
            assert any(r['vehicle']==chosen['Chiasso'].vehicle and r['delta_s']==420 for r in a['candidates'])
            row.update(replayed_label=chosen['Chiasso'].label,delta_s=420,expected_next=chosen['Como S Giovanni'].onward)
        if args.old_exe:
            old=run(args.old_exe,args.old_file)
            assert old['candidates']==first['candidates'] and old['total']==first['total']
            row['row_calendar_reads']=old['search_reads']
        report.append(row);totals+=len(ref)
    print(json.dumps(dict(edition=m['edition'],bbox=[v/1e5 for v in m['box']],object_bytes=args.file.stat().st_size,
        checked_candidates=totals,reader_bytes=first['reader_bytes'],search_bytes=first['search_bytes'],cases=report,
        source_runs_by_service_date=coverage(by,active)),indent=2,ensure_ascii=False))

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__)
    for n in ('region','exe','file'):a.add_argument(n,type=Path)
    for n in ('old-exe','old-file','source'):a.add_argument('--'+n,type=Path)
    check(a.parse_args())
