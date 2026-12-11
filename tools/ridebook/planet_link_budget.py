#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Measure a ceiling for the Nigiri through-link file from routes and trips. Includes all countries in the input."""
import argparse
import json
from pathlib import Path
from planet_links import source, PASSENGER, PER, PAGE

def key(raw):
    a,sep,b=raw.partition(b'_')
    return int(a),int(b) if sep else 0

def first_key(f,low,high,want):
    # Nigiri writes one physical line per CSV row in transport/section order.
    while high-low>65536:
        f.seek((high+low)//2);f.readline();pos=f.tell()
        if pos>=high:break
        row=f.readline()
        if key(row[:row.index(b',')])>=want:high=pos
        else:low=f.tell()
    f.seek(low)
    while True:
        pos=f.tell();row=f.readline()
        if not row or key(row[:row.index(b',')])>=want:return pos

def count_calls(path,ranges):
    calls=peak=0;end=path.stat().st_size
    with path.open('rb',buffering=262144) as f:
        if not f.readline().startswith(b'trip_id,arrival_time,departure_time,stop_id,stop_sequence,'):
            raise ValueError('Expected the Nigiri stop_times layout')
        low=f.tell()
        for first,last,expected in ranges:
            start=first_key(f,low,end,key(first));f.seek(start)
            prev=None;seen=n=0;want=key(last)
            while True:
                row=f.readline()
                if not row:low=end;break
                tid=row[:row.index(b',')]
                if tid!=prev:
                    if prev is None and tid!=first:raise ValueError('Missing first rail section')
                    if prev==last or key(tid)>want:
                        low=f.tell()-len(row);break
                    if prev is not None and key(tid)<=key(prev):raise ValueError('Unsorted call groups')
                    peak=max(peak,n);n=0;seen+=1;prev=tid
                n+=1;calls+=1
            peak=max(peak,n)
            if seen!=expected or prev!=last:raise ValueError('Incomplete rail range')
    return calls,peak

def budget(src,include_calls=False):
    if include_calls and not src.is_dir():raise ValueError('Supply an unpacked Nigiri export for ranged reads')
    trips=railrows=split=pairs=0;ranges=[];active=None
    with source(src) as table:
        h,rows=table('routes');ri,ty=map(h.index,('route_id','route_type'))
        rail={r[ri] for r in rows if int(r[ty]) in PASSENGER}
        h,rows=table('trips');ri,si,bi,ti=map(h.index,('route_id','service_id','block_id','trip_id'))
        prev=None
        for row in rows:
            trips+=1
            if row[ri] not in rail:
                prev=None
                if active:ranges.append(active);active=None
                continue
            railrows+=1
            if include_calls:
                tid=row[ti].encode('ascii')
                if active: active[1]=tid;active[2]+=1
                else: active=[tid,tid,1]
            if not row[bi]:prev=None;continue
            split+=1;k=(row[bi],row[si]);pairs+=k==prev;prev=k
    result=dict(trip_rows=trips,passenger_rail_rows=railrows,split_rail_rows=split,
                possible_adjacent_pairs=pairs,through_link_bytes_ceiling=PAGE*(1+(pairs+PER-1)//PER))
    if include_calls:
        if active:ranges.append(active)
        n,peak=count_calls(src/'stop_times.txt',ranges)
        result.update(rail_ranges=len(ranges),rail_call_rows=n,max_calls_per_section=peak,
                      flat_call_and_trip_bytes=16*n+32*railrows)
    return result

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('export',type=Path)
    a.add_argument('--calls',action='store_true',help='also count every rail call in a seekable unpacked Nigiri export')
    args=a.parse_args();print(json.dumps(budget(args.export,args.calls),indent=2))
