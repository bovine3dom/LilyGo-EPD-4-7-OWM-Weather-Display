#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Extract complete passenger-rail runs touching a rectangle from an unpacked, UTC Nigiri GTFS export."""
import argparse
import csv
import gzip
import json
import math
from pathlib import Path
import tempfile
from itertools import groupby, islice
from planet_links import seconds
from rail_modes import profile_options, source_policy
from planet_link_budget import first_key, key

UNIT=100000
HALO=1000 # metres; the reader accepts fixes up to 750 m from a served platform
COLS=('trip_id','arrival_time','departure_time','stop_id','stop_sequence')

def table(src,name):
    with (src/(name+'.txt')).open(encoding='utf-8-sig',newline='') as f:
        yield from csv.DictReader(f)

def box_e5(coords):
    w,s,e,n=(round(float(v)*UNIT) for v in coords)
    if not -179*UNIT<=w<e<=179*UNIT or not -80*UNIT<=s<n<=80*UNIT:raise ValueError('Select a regional rectangle within 80 degrees of the equator')
    return w,s,e,n

def expand(box):
    w,s,e,n=box;dy=math.ceil(HALO/1.10)
    dx=math.ceil(HALO/(1.10*math.cos(math.radians(max(abs(n),abs(s))/UNIT+.02))))
    return w-dx,s-dy,e+dx,n+dy

def inside(box,lat,lon):return box[0]<=lon<=box[2] and box[1]<=lat<=box[3]
def coord(s):return round(float(s)*UNIT)
def choose_stops(src,outer):
    ids=set();parents=set()
    for r in table(src,'stops'):
        if r['location_type'] not in ('','0') or not r['stop_lat'] or not r['stop_lon']:continue
        if inside(outer,coord(r['stop_lat']),coord(r['stop_lon'])):
            ids.add(r['stop_id'].encode('ascii'))
            if r['parent_station']:parents.add(r['parent_station'])
    # An observation on one platform must see all passenger calls of that exported station.
    if parents:
        with (src/'stops.txt').open(encoding='utf-8-sig',newline='') as f:
            rd=csv.reader(f);h=next(rd);p,k,ty=(h.index(x) for x in ('parent_station','stop_id','location_type'))
            for row in rd:
                if row[p] in parents and row[ty] in ('0',''):ids.add(row[k].encode('ascii'))
    return ids

def label(route,short):
    route=' '.join(route.split());short=' '.join(short.split())
    if short and short.isdecimal() and route and short not in route.split():return route+' '+short
    return short or route or 'Rail'

def chunks(src,routes,stats):
    with (src/'trips.txt').open(encoding='utf-8-sig',newline='') as f:
        rd=csv.reader(f);h=next(rd);ri,ti,si,bi,ni=(h.index(x) for x in ('route_id','trip_id','service_id','block_id','trip_short_name'))
        for rail,rows in groupby(rd,lambda r:r[ri] in routes):
            if not rail:continue
            while chunk:=list(islice(rows,2048)):
                records=[]
                for r in chunk:
                    k=r[ti].encode('ascii');v,s=key(k);block=r[bi]
                    if (b'_' in k)!=(block!='') or (block and int(block)!=v):raise ValueError('Expected Nigiri transport and section keys')
                    if not 0<=v<2**32 or not 0<=s<65536:raise ValueError('Section key out of range')
                    records.append((k,v,s,int(r[si]),label(routes[r[ri]],r[ni]),bool(block)))
                stats['scanned_rail_sections']+=len(records)
                yield records

def sections(src,routes,spatial,stats):
    path=src/'stop_times.txt';end=path.stat().st_size
    with path.open('rb',buffering=262144) as f:
        h=next(csv.reader([f.readline().decode('utf-8-sig')]))
        if tuple(h[:5])!=COLS:raise ValueError('Expected the ordered Nigiri stop_times layout')
        low=f.tell();prior=None
        for records in chunks(src,routes,stats):
            target=records[0][0]
            if prior is not None and key(target)<=prior:raise ValueError('Trip order')
            f.seek(low);pos=low;line=f.readline()
            if line.partition(b',')[0]!=target:
                pos=first_key(f,low,end,key(target));f.seek(pos);line=f.readline()
            for k,v,s,cal,name,split in records:
                if line.partition(b',')[0]!=k:raise ValueError('Missing call group '+k.decode())
                lines=[];touch=False
                while line and line.partition(b',')[0]==k:
                    if not touch:touch=line.split(b',',4)[3] in spatial
                    lines.append(line);pos=f.tell();line=f.readline()
                if len(lines)<2:raise ValueError('A rail section needs two calls')
                yield (v,s,cal,name,split,lines,touch)
            low=pos;prior=key(records[-1][0])

def decoded(group,indices,spatial):
    # A transport can change label or accessibility at a shared stop. Join only checked boundaries.
    if not any(s[-1] for s in group):return
    ac,dc,pc,oc=indices
    runs=[];last=None
    for v,start,cal,name,split,lines,_ in group:
        calls=[]
        for i,b in enumerate(lines):
            r=next(csv.reader([b.decode('utf-8')]))
            a,d=seconds(r[ac]),seconds(r[dc]);pickup=int(r[pc] or 0);drop=int(r[oc] or 0)
            if int(r[4])!=i or not (0<=pickup<=3 and 0<=drop<=3) or d<a or (calls and a<calls[-1][2]):
                raise ValueError(f'Invalid timed call {v}_{start}:{i}')
            calls.append([int(r[3]),a,d,pickup|(drop<<2),name])
        if (split and last and last[0] and start==last[1] and runs[-1][2]==cal and
            runs[-1][3][-1][0]==calls[0][0] and runs[-1][3][-1][1]<=calls[0][2]):
            prev=runs[-1][3][-1];prev[2]=calls[0][2];prev[3]=(prev[3]&12)|(calls[0][3]&3);prev[4]=name
            runs[-1][3].extend(calls[1:])
        else:runs.append([v,start,cal,calls])
        last=split,start+len(calls)-1
    for run in runs:
        if any(c[0] in spatial and c[3]!=5 for c in run[3]):yield run

def places(src,wanted):
    platforms={};parents=set();names={}
    for r in table(src,'stops'):
        k=r['stop_id']
        if k not in wanted:continue
        if r['location_type'] not in ('0','') or not r['stop_lat'] or not r['stop_lon']:raise ValueError('Incomplete served platform '+k)
        if k in platforms:raise ValueError('Duplicate platform '+k)
        parent=r['parent_station'] or k
        platforms[k]=[parent,coord(r['stop_lat']),coord(r['stop_lon'])]
        if parent!=k:parents.add(parent)
        else:names[k]=r['stop_name']
    if wanted!=platforms.keys():raise ValueError('Missing served platform')
    if parents:
        for r in table(src,'stops'):
            if r['stop_id'] in parents:
                if r['location_type']!='1':raise ValueError('Invalid station parent')
                names[r['stop_id']]=r['stop_name']
        if parents-names.keys():raise ValueError('Missing station parent')
    return dict(platforms=platforms,names=names)

def extract(src,out,box,edition,also=None):
    if len(bytes.fromhex(edition))!=32 or len(edition)!=64:raise ValueError('Supply the SHA-256 of the source edition')
    if out.exists():raise ValueError('Choose a new extract directory')
    out.parent.mkdir(parents=True,exist_ok=True)
    stats=dict(scanned_rail_sections=0,runs=0,calls=0,max_seconds=0)
    allowed=source_policy(src,edition,also)
    zones={r['agency_id']:r['agency_timezone'] for r in table(src,'agency')}
    routes={}
    for r in table(src,'routes'):
        if int(r['route_type']) in allowed:
            if zones.get(r['agency_id']) not in ('UTC','Etc/UTC'):raise ValueError('Use the UTC-normalized Nigiri export')
            routes[r['route_id']]=r['route_short_name']
    outer=expand(box);physical=choose_stops(src,outer);numeric=set(map(int,physical))
    with (src/'stop_times.txt').open() as f:h=next(csv.reader(f))
    indices=tuple(h.index(k) for k in ('arrival_time','departure_time','pickup_type','drop_off_type'))
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        tmp=Path(tmp);stage=tmp/'region';stage.mkdir();used=set();services=set()
        with gzip.open(stage/'runs.jsonl.gz','wt',encoding='utf-8',compresslevel=2) as dst:
            for _,items in groupby(sections(src,routes,physical,stats),lambda s:s[0]):
                for v,s,cal,calls in decoded(list(items),indices,numeric):
                    if len(calls)>65535 or calls[-1][2]>=14*86400:raise ValueError('Run exceeds format limits')
                    stats['runs']+=1;stats['calls']+=len(calls);stats['max_seconds']=max(stats['max_seconds'],calls[-1][2])
                    used.update(c[0] for c in calls);services.add(cal)
                    dst.write(json.dumps([v,s,cal,calls],separators=(',',':'),ensure_ascii=False)+'\n')
        p=places(src,set(map(str,used)))
        with gzip.open(stage/'places.json.gz','wt',encoding='utf-8',compresslevel=2) as dst:json.dump(p,dst,ensure_ascii=False,separators=(',',':'))
        meta=dict(schema=2,edition=edition.lower(),box=box,outer=outer,services=sorted(services),**stats)
        (stage/'region.json').write_text(json.dumps(meta,separators=(',',':'))+'\n')
        # Keep the source calendars with the extract. Only referenced service IDs are needed.
        wanted=set(map(str,services))
        for name in ('calendar','calendar_dates'):
            if not (src/(name+'.txt')).exists():continue
            with (src/(name+'.txt')).open(encoding='utf-8-sig',newline='') as f,(stage/(name+'.txt')).open('w',newline='') as dst:
                rd=csv.reader(f);h=next(rd);col=h.index('service_id');wr=csv.writer(dst);wr.writerow(h)
                wr.writerows(r for r in rd if r[col] in wanted)
        stage.rename(out)
    print(json.dumps({**stats,'used_platforms':len(used),'calendar_ids':len(services)}),flush=True)

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('export',type=Path);a.add_argument('out',type=Path)
    a.add_argument('--bbox',nargs=4,required=True,metavar=('WEST','SOUTH','EAST','NORTH'))
    a.add_argument('--edition',required=True)
    profile_options(a)
    args=a.parse_args();extract(args.export,args.out,box_e5(args.bbox),args.edition,args.also)
