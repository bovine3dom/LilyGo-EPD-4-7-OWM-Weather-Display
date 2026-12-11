#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare dated candidate legs on the card with the original Nigiri shape coordinates and stop measures."""
import argparse
from bisect import bisect_left,bisect_right
from collections import Counter,defaultdict
import csv
from datetime import date
import json
from math import cos,hypot,radians,floor
from statistics import median
from pathlib import Path
import struct
import subprocess
import sys
import zlib
from check_station_region import sources,SITES

SUNDAY=date(2026,12,13)
BPS=[0,100,2500,5000,5000,7500,9900,10000]

def sunday(region):
    p={s:SITES[s] for s in ('Lugano','Chiasso','Como S Giovanni','Milano Centrale','Genova PP','Ventimiglia','Nice Ville')}
    p['Sanremo']=(7.7840193,43.826132)
    by,active,_=sources(region,p);at={s:{(c.vehicle,c.section):c for c in cs if active(c.calendar,SUNDAY)} for s,cs in by.items()}
    out={}
    def add(key,ordinal,name,line):out[(*key,ordinal)]=(name,line)
    for places,line,prefer in [(('Genova PP','Sanremo','Ventimiglia'),'Ponente','IC 633'),(('Ventimiglia','Nice Ville'),'Cote dAzur','TER'),
                                (('Lugano','Chiasso','Como S Giovanni'),'Milano','S10 25117')]:
        options=[]
        for k in set.intersection(*(set(at[p]) for p in places)):
            calls=[at[p][k] for p in places]
            if all(a.ordinal<b.ordinal for a,b in zip(calls,calls[1:])):options.append((calls[0].label,k,calls))
        if not options:continue
        label,k,calls=min(options,key=lambda r:(r[0]!=prefer,not r[0].startswith(prefer),r[1]))
        if line=='Ponente':
            add(k,calls[1].ordinal-1,label+' into Sanremo',line);add(k,calls[1].ordinal,label+' out of Sanremo',line)
        elif line=='Milano':add(k,calls[-1].ordinal-1,label+' into Como',line)
        else:add(k,calls[0].ordinal,label+' from Ventimiglia',line);add(k,calls[-1].ordinal-1,label+' into Nice',line)
    return out

def seek(f,first,size,target,col):
    # Both original tables use numeric transport order. The trip ID is in a different column in each.
    def vehicle(b):return int(b.split(b',',col+1)[col].partition(b'_')[0])
    low,high=first,size
    while high-low>32768:
        f.seek((low+high)//2);f.readline();pos=f.tell()
        if pos>=high:break
        row=f.readline()
        if vehicle(row)>=target:high=pos
        else:low=f.tell()
    f.seek(low)
    while True:
        row=f.readline()
        if not row or vehicle(row)>target:return
        if vehicle(row)==target:yield next(csv.reader([row.decode()]))

def raw_trips(src,vehicles):
    result=defaultdict(list)
    with (src/'trips.txt').open('rb') as t,(src/'stop_times.txt').open('rb') as f:
        th=t.readline().decode().strip().split(',');ch=f.readline().decode().strip().split(',');to,fo=t.tell(),f.tell()
        ts=(src/'trips.txt').stat().st_size;fs=(src/'stop_times.txt').stat().st_size
        for v in sorted(vehicles):
            calls=defaultdict(list)
            for row in seek(f,fo,fs,v,0):calls[row[0]].append(dict(zip(ch,row)))
            for row in seek(t,to,ts,v,2):
                d=dict(zip(th,row));tid=d['trip_id'];offset=int(tid.partition('_')[2] or 0)
                result[v].append((offset,d['shape_id'],int(d['service_id']),calls[tid]))
    return result

def raw_shapes(src,need):
    # One physical line per Nigiri record. Groups are contiguous. Decode every selected vertex with csv.reader.
    out={s:[] for s in need};keys={s.encode():s for s in need};prev=None;use=None
    with (src/'shapes.txt').open('rb') as f:
        f.readline()
        while block:=f.read(64*1024):
            if not block.endswith(b'\n'):block+=f.readline()
            last=block.rfind(b'\n',0,len(block)-1)+1;first=block.partition(b',')[0];tail=block[last:block.index(b',',last)]
            if first==tail and first not in keys:prev=first;use=None;continue
            for b in block.splitlines():
                k=b[:b.index(b',')]
                if k!=prev:prev=k;use=keys.get(k)
                if use is None:continue
                _,y,x,seq,d=next(csv.reader([b.decode()]));pts=out[use]
                if int(seq)!=len(pts):raise ValueError('Original curve vertex order')
                pts.append((float(d),float(y),float(x)))
    return {k:([v[0] for v in vs],vs) for k,vs in out.items() if vs}

def wrap(x):return (x+180)%360-180

def point(shape,d):
    ds,vs=shape;j=max(1,min(len(ds)-1,bisect_left(ds,d)));a,y,x=vs[j-1];b,v,u=vs[j];t=(d-a)/(b-a)
    return y+t*(v-y),wrap(x+t*wrap(u-x))

def metres(a,b):return hypot((a[0]-b[0])*111320,wrap(a[1]-b[1])*111320*cos(radians((a[0]+b[0])*.5)))

def spines(path):
    raw=zlib.decompress(path.read_bytes()[8:]);fmt=struct.Struct('<32s4i5I');out={};mx=111320*cos(radians(47.1))
    for i in range(struct.unpack_from('<H',raw,4)[0]):
        name,_,_,_,_,at,n,*_=fmt.unpack_from(raw,8+i*fmt.size);name=name.partition(b'\0')[0].decode('latin1')
        vs=[(47.1+y/111132,9+x/mx) for x,y,_ in struct.iter_unpack('<iif',raw[at:at+12*n])];out[name]=vs
    return out

def nearest(p,line):
    xscale=111320*cos(radians(p[0]));best=float('inf')
    for a,b in zip(line,line[1:]):
        x,y=(a[1]-p[1])*xscale,(a[0]-p[0])*111320;dx,dy=(b[1]-a[1])*xscale,(b[0]-a[0])*111320;span=dx*dx+dy*dy
        t=max(0,min(1,-(x*dx+y*dy)/span)) if span else 0;best=min(best,hypot(x+t*dx,y+t*dy))
    return best

def clock(raw):
    h,m,s=map(int,raw.split(':'));return h*3600+m*60+s

def check(a):
    meta=json.loads(a.pack_report.read_text());oracle=json.loads(a.station_oracle.read_text());assert meta['edition']==oracle['edition']
    targets={}
    for case in oracle['cases']:
        for r in case['candidates']:
            if 'call' in r:targets[r['vehicle'],r['section'],r['call']]=(r['label'],None)
    special=sunday(a.field_region);targets.update(special);network=spines(a.field_book)
    tr=raw_trips(a.original,{v for v,_,_ in targets});legs={};needed=set();platforms=set()
    for key in targets:
        v,s,call=key;abs_call=s+call
        hit=next(((rows[abs_call-at:abs_call-at+2],shape,sid) for at,shape,sid,rows in tr[v] if at>=s and at<=abs_call<at+len(rows)-1),None)
        if hit:
            rows,shape,_=hit
            if shape and all(r['shape_dist_traveled'] for r in rows):needed.add(shape);platforms.update(r['stop_id'] for r in rows)
        legs[key]=hit
    shapes=raw_shapes(a.original,needed);assert shapes.keys()==needed
    with (a.original/'stops.txt').open(encoding='utf-8-sig',newline='') as f:
        stations={r['stop_id']:(float(r['stop_lat']),float(r['stop_lon'])) for r in csv.DictReader(f) if r['stop_id'] in platforms}
    counts=Counter();worst=0;point_count=0;conservative=0;max_reads=0;field=[];located=Counter();progress_errors=[];time_errors=[];max_fix_reads=0;outliers=Counter()
    for k,(label,line) in targets.items():
        hit=legs[k];cmd=[str(a.probe),str(a.stations),str(a.routes),meta['edition'],meta['station_sha256'],*map(str,k),*map(str,BPS)]
        fix_case=None
        if hit and hit[1] and hit[1] in shapes and all(r['shape_dist_traveled'] for r in hit[0]):
            left,right=(float(r['shape_dist_traveled']) for r in hit[0]);length=floor(right*100+.5)-floor(left*100+.5)
            if length>=4:
                actual=length*3/8;mid=round(actual);window=min(100000,max(1,length//4))
                lo=max(0,mid-window);hi=min(length,mid+window);y,x=point(shapes[hit[1]],left+3*(right-left)/8)
                for dy in (54,1000000): # 6 m north, then a clearly inconsistent fix at the same time
                    cmd+=['--fix',str(round(y*1e6)+dy),str(round(x*1e6)),str(lo),str(hi),'60']
                fix_case=actual
        got=json.loads(subprocess.check_output(cmd));status=got['status'];counts[status]+=1;record=dict(label=label,vehicle=k[0],run_start=k[1],call=k[2],status=status,flags=got.get('flags',0))
        # A terminal call of this dated run can also be the first call of a different (e.g. new calendar) section.
        if status=='outside leg':
            assert k[2]+1==got['run_calls'] and not got['points']
            if k in special:raise ValueError('Field sample at a terminal call')
            continue
        if not hit:raise ValueError(f'No original section for {k}: {got}')
        rows,shape,sid=hit;assert sid==got['service']
        if not shape or not all(r['shape_dist_traveled'] for r in rows):
            assert status=='missing shape or anchors' and not got['points'],(k,got)
        else:
            sh=shapes[shape];ds=sh[0];d0,d1=(float(r['shape_dist_traveled']) for r in rows);points=[point(sh,d0+(d1-d0)*bp/10000) for bp in BPS]
            record['source_shape']=shape;record['source_leg_m']=round(d1-d0,1)
            rmax=max((ds[i]-ds[i-1] for i in range(max(1,bisect_right(ds,d0)),min(len(ds),bisect_left(ds,d1)+1))),default=0)
            anchor=max(metres(p,stations[r['stop_id']]) for p,r in zip((points[0],points[-1]),rows))
            if k in special:
                record.update(largest_source_gap_m=round(rmax,1),worst_platform_offset_m=round(anchor,1))
                sampled=[point(sh,d0+(d1-d0)*i/40) for i in range(41)]
                if line in network:record['max_source_offset_from_field_rail_m']=round(max(nearest(p,network[line]) for p in sampled),1)
            if status=='ok':
                assert rmax<=meta['max_source_gap_m']+.02 and anchor<=meta['max_platform_distance_m']+meta['simplification_m']+.3,(k,'unsafe admission',rmax,anchor)
                assert abs(got['length_cm']/100-(d1-d0))<=.011 and len(got['points'])==len(BPS)
                times=[clock(rows[0]['departure_time']),clock(rows[1]['arrival_time'])];err=0
                for i,(real,r) in enumerate(zip(points,got['points'])):
                    assert r['bp']==BPS[i];e=metres(real,(r['lat_e6']/1e6,r['lon_e6']/1e6));err=max(err,e)
                    assert e<=meta['simplification_m']+.35,(k,BPS[i],e)
                    ref=r['reference_service_s']
                    if times[1]>times[0]:assert abs(ref-times[0]-(times[1]-times[0])*BPS[i]/10000)<=1.01
                    else:assert ref is None
                    if i==4:assert r['page_reads']==0
                point_count+=len(BPS);worst=max(worst,err);max_reads=max(max_reads,got['header_and_leg_reads'])
                if fix_case is not None:
                    fix,far=got['fixes'];located[fix['status']]+=1;outliers[far['status']]+=1
                    assert fix['status'] in ('ok','ambiguous','window too wide','window edge') and far['status'] in ('no match','window too wide'),(k,fix,far)
                    if fix['status']=='ok':
                        assert fix['lateral_m']<=15,(k,fix)
                        progress_errors.append(abs(fix['progress_cm']-fix_case)/100)
                        if times[1]>times[0]:time_errors.append(abs(fix['reference_service_s']-(times[0]+3*(times[1]-times[0])/8)))
                    max_fix_reads=max(max_fix_reads,fix['page_reads'],far['page_reads'])
                if line:record['max_encoding_error_m']=round(err,3)
            else:
                assert status=='uncertain path' and got['flags'] and not got['points'],(k,got)
                if got['flags']&1:assert anchor>=meta['max_platform_distance_m']-meta['simplification_m']-.3,(k,anchor)
                if got['flags']&2 and rmax<meta['max_source_gap_m']-.02:conservative+=1
        if k in special:field.append(record)
    return dict(edition=meta['edition'],station_sha256=meta['station_sha256'],route_sha256=meta['sha256'],checked_legs=len(targets),status=dict(counts),
                checked_positions=point_count,max_source_position_error_m=round(worst,3),max_cold_header_and_leg_reads=max_reads,
                conservative_gap_flags_on_boundary_chords=conservative,field_sunday=field,
                synthetic_fix=dict(perturbation='6 metres north of the original curve at 3/8 of the leg, within a known window of up to 1 km each way',
                                   status=dict(located),outlier_status_1_degree_north=dict(outliers),max_page_reads=max_fix_reads,
                                   median_absolute_progress_error_m=round(median(progress_errors),2),max_absolute_progress_error_m=round(max(progress_errors),2),
                                   median_reference_time_error_s=round(median(time_errors),2),max_reference_time_error_s=round(max(time_errors),2)))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('original','stations','routes','pack_report','station_oracle','field_region','field_book','probe'):p.add_argument(n,type=Path)
    a=p.parse_args();print(json.dumps(check(a),indent=2,ensure_ascii=False))
