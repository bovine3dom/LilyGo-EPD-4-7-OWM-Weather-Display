#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare the original local-clock publisher files with the card, including future month/weekday patterns."""
import argparse
import calendar
from collections import Counter,defaultdict
import csv
from datetime import date,datetime,time,timedelta
from functools import lru_cache
import hashlib
import io
import json
from math import cos,radians
from pathlib import Path
import subprocess
from zipfile import ZipFile
from zoneinfo import ZoneInfo
DAY=timedelta(days=1);EPOCH=date(1970,1,1);WEEK='monday tuesday wednesday thursday friday saturday sunday'.split()
# Coordinates are latitude then longitude. Match original platform and station positions within 400 m.
AXES={'gb':[(53.9583,-1.0930),(54.9683,-1.6172),(55.77434,-2.01097),(55.9520,-3.1883)],
      'enterprise':[(54.59493,-5.94001),(54.18866,-6.36253),(54.00114,-6.41252),(53.7120,-6.3355),(53.3524,-6.2480)]}
AXES['ni']=AXES['ni-history']=[(54.59493,-5.94001),(54.7179,-6.2112),(54.8645,-6.2853),(55.13394,-6.6626),(54.99324,-7.31277)]
def rows(z,t):
    with z.open(t+'.txt') as f,io.TextIOWrapper(f,'utf-8-sig',newline='') as text:yield from csv.DictReader(text)
def sec(s):
    h,m,s=map(int,s.split(':'));return h*3600+m*60+s
def day(s):return date.fromisoformat(s)
def original(p,coords):
    with ZipFile(p) as z:
        info=next(rows(z,'feed_info'));st={r['stop_id']:r for r in rows(z,'stops')}
        ids={};at={}
        for k,r in st.items():
            if r.get('location_type') not in ('','0') or not r['stop_lat'] or not r['stop_lon']:continue
            par=r.get('parent_station') or k;ids[k]=par
            for point in (r,st[par]):
                if not point['stop_lat'] or not point['stop_lon']:continue
                for j,(y,x) in enumerate(coords):
                    if ((float(point['stop_lon'])-x)*111320*cos(radians(y)))**2+((float(point['stop_lat'])-y)*111320)**2<=400**2:at[par]=j
        member={k:at[v] for k,v in ids.items() if v in at};lines={r['route_id']:r['route_short_name'] for r in rows(z,'routes') if r['route_type']=='2'}
        trips={};calls=defaultdict(list)
        for t in rows(z,'trips'):
            if t['route_id'] not in lines:continue
            short=t.get('trip_short_name') or (t['trip_headsign'] if t['trip_headsign'].isdecimal() else '')
            route=lines[t['route_id']] or '';name=route+' '+short if short.isdecimal() and route and short not in route.split() else (short or route or 'Rail')
            trips[t['trip_id']]=t['service_id'],name
        for r in rows(z,'stop_times'):
            p=r['stop_id'];t=r['trip_id']
            if p in member and t in trips and r.get('timepoint')!='0' and (r.get('pickup_type'),r.get('drop_off_type'))!=('1','1'):
                calls[t].append((int(r['stop_sequence']),member[p],sec(r['arrival_time']),sec(r['departure_time'])))
        patterns=defaultdict(Counter);seq=list(range(len(coords)))
        for t,path in calls.items():
            path.sort();order=[p[1] for p in path]
            if order!=seq and order!=seq[::-1]:continue
            service,label=trips[t];patterns[service]['F' if order==seq else 'R',label,tuple(i for r in path for i in r[2:])]+=1
        bases={r['service_id']:r for r in rows(z,'calendar') if r['service_id'] in patterns} if 'calendar.txt' in z.namelist() else {}
        ex={(r['service_id'],r['date']):r['exception_type'] for r in rows(z,'calendar_dates') if r['service_id'] in patterns} if 'calendar_dates.txt' in z.namelist() else {}
    @lru_cache(None)
    def table(d):
        key=d.strftime('%Y%m%d');result=Counter()
        for k,cs in patterns.items():
            r=bases.get(k);op=ex.get((k,key));active=(op=='1') if op else (r and r['start_date']<=key<=r['end_date'] and r[WEEK[d.weekday()]]=='1')
            if active:result.update(cs)
        return result
    parse=lambda t:datetime.strptime(t,'%Y%m%d').date()
    return parse(info['feed_start_date']),parse(info['feed_end_date']),table

def check(manifest,card,reader,paths,axis):
    m=json.loads(manifest.read_text());coords=AXES[axis];src=[]
    for p,e in zip(paths,m['manifest']['editions'],strict=True):
        with p.open('rb') as f:assert hashlib.file_digest(f,'sha256').hexdigest()==e['sha256']
        lo,hi,read=original(p,coords);assert lo<=day(e['first'])<=day(e['last'])<=hi
        src.append((day(e['first']),day(e['last']),read))
    def dated(d):
        lo,hi,read=next(v for v in reversed(src) if v[0]<=d);assert d<=hi
        return read(d)
    if axis=='gb':
        dates=['2026-09-11','2026-10-25','2026-11-18','2026-12-10','2026-12-25','2027-02-02','2031-02-02','2031-10-26','2031-12-10','2031-07-04']
    elif axis=='ni':dates=['2026-12-10','2026-12-12','2026-12-13','2026-12-14','2031-07-04']
    elif axis=='ni-history':dates=['2026-07-03','2026-12-10','2031-02-02','2031-07-04','2031-12-10']
    else:dates=['2026-12-13','2026-12-25','2027-03-28','2027-07-04','2031-07-04','2031-12-10']
    result=[]
    for t in dates:
        d=day(t);published=src[0][0]<=d<=src[-1][1]
        args=[reader,card,m['pack']['edition'],str((d-EPOCH).days),*[str(round(v*100000)) for p in coords for v in p]]
        out=subprocess.check_output(args,text=True).splitlines();zone,stamp,basis=out[0].split('\t');clock=m['manifest']['editions'][-1]['zone']
        assert zone==clock and int(stamp)==int(datetime.combine(d,time(12),ZoneInfo(clock)).timestamp())-43200
        assert basis==('published' if published else 'usual')
        got=Counter();evidence=defaultdict(list)
        for r in out[1:]:
            _,direction,label,yes,total,*times=r.split('\t');k=(direction,label,tuple(map(int,times)));got[k]+=1;evidence[k].append((int(yes),int(total)))
        row=dict(service_date=t,basis=basis,through_runs=got.total(),service_zero_utc=datetime.fromtimestamp(int(stamp),ZoneInfo('UTC')).isoformat())
        if published:
            want=dated(d);assert got==want,(axis,t,(got-want).most_common(2),(want-got).most_common(2))
        else:
            month=m['reference_months'][d.month-1];row['reference_month']=month;days=[]
            if month:
                first=day(month+'-01');days=[first+DAY*i for i in range(calendar.monthrange(first.year,first.month)[1]) if (first+DAY*i).weekday()==d.weekday()]
            audits=[dated(ref) for ref in days]
            # Each retained result must have this direction, number and these times on the published weekdays.
            # Two trips with the same label and times require two source occurrences, including on shared dates.
            for k,values in evidence.items():
                for j,(yes,n) in enumerate(sorted(values,reverse=True),start=1):
                    assert n==len(days) and yes>=3 and 4*yes>=3*n and sum(cs[k]>=j for cs in audits)>=yes,(axis,t,k,j,values)
            row['checked_reference_dates']=[x.isoformat() for x in days]
        result.append(row)
    assert any(r['through_runs'] and r['basis']=='published' for r in result)
    if axis=='ni':assert m['recurring_runs']==0 and all(not r['through_runs'] for r in result if r['basis']=='usual')
    else:assert any(r['through_runs'] and r['basis']=='usual' for r in result)
    return dict(corridor=axis,coordinates=coords,object_sha256=m['object_sha256'],byte_length=card.stat().st_size,
                original_editions=m['manifest']['editions'],cases=result)
if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('axis',choices=AXES)
    for n in ('manifest','card','reader'):a.add_argument(n,type=Path)
    a.add_argument('sources',nargs='+',type=Path);args=a.parse_args();print(json.dumps(check(args.manifest,args.card,args.reader,args.sources,args.axis),indent=2,ensure_ascii=False))
