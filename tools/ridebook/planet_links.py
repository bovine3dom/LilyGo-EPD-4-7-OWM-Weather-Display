#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a read-only, edition-scoped index of verified section boundaries in a Nigiri GTFS export."""
import argparse
from collections import Counter
import csv
from contextlib import contextmanager, ExitStack
from dataclasses import dataclass
from itertools import groupby
import io
import json
from pathlib import Path
import struct
import tempfile
from zipfile import ZipFile
from zlib import crc32
from rail_modes import PASSENGER, profile_options, source_policy

PAGE=4096
HEAD=struct.Struct('<4sHHII32s')
DATA=struct.Struct('<4sIHH')
LINK=struct.Struct('<IHHIIII') # transport, from/to section offset, calendar, stop, arrival/departure in service-day seconds
PER=(PAGE-4-DATA.size)//LINK.size

@contextmanager
def source(src):
    with ExitStack() as stack:
        z=None if src.is_dir() else stack.enter_context(ZipFile(src))
        def table(name):
            raw=z.open(name+'.txt') if z else (src/(name+'.txt')).open('rb')
            f=stack.enter_context(io.TextIOWrapper(raw,encoding='utf-8-sig',newline=''))
            r=csv.reader(f);return next(r),r
        yield table

def seconds(v):
    h,m,s=map(int,v.split(':'))
    if h<0 or not 0<=m<60 or not 0<=s<60:raise ValueError('bad time')
    return h*3600+m*60+s

@dataclass
class Segment:
    vehicle:int; start:int; service:int; first:int; departure:int; last:int; arrival:int; calls:int

def segment(trip,rows,cols):
    block,key,service=trip
    vehicle,offset=map(int,key.split('_'))
    if block!=str(vehicle) or not 0<=vehicle<2**32 or not 0<=offset<65536:return None
    si,ai,di,seq=cols;first=dep=last=arr=prev=0;count=0
    for row in rows:
        stop=int(row[si]);a,d=seconds(row[ai]),seconds(row[di])
        if not (int(row[seq])==count and prev<=a<=d<2**32 and 0<=stop<2**32):return None
        if not count:first,dep=stop,d
        last,arr,prev=stop,a,d;count+=1
    service=int(service)
    if count<2 or not 0<=service<2**32:return None
    return Segment(vehicle,offset,service,first,dep,last,arr,count)

def links(table,stats,allowed=PASSENGER):
    h,rows=table('routes');ri,ty=map(h.index,('route_id','route_type'))
    rail={r[ri] for r in rows if int(r[ty]) in allowed}
    h,trips=table('trips');ri,si,ti,bi=map(h.index,('route_id','service_id','trip_id','block_id'))
    h,calls=table('stop_times');tid=h.index('trip_id');cols=tuple(map(h.index,('stop_id','arrival_time','departure_time','stop_sequence')))
    groups=groupby(calls,lambda x:x[tid]);prev=lastkey=None
    for trip in trips:
        stats['trip_rows']+=1
        key=trip[ti];at,rows=next(groups,(None,()))
        if at!=key:raise ValueError('Trips and calls must use Nigiri transport order: '+key)
        current=None
        if trip[ri] in rail:
            stats['passenger_rail_rows']+=1
            if trip[bi]:
                try:current=segment((trip[bi],key,trip[si]),rows,cols)
                except (ValueError,IndexError):pass
                if current is None:stats['invalid_sections']+=1
        if current:
            k=(current.vehicle,current.start)
            if lastkey is not None and k<=lastkey:raise ValueError('Split trip key out of order or duplicated')
            lastkey=k
        if prev and current and prev.vehicle==current.vehicle:
            if (prev.service==current.service and prev.start+prev.calls-1==current.start and
                prev.last==current.first and prev.arrival<=current.departure):
                stats['links']+=1
                yield prev.vehicle,prev.start,current.start,prev.service,prev.last,prev.arrival,current.departure
            else:
                stats['unverified_boundaries']+=1
        prev=current # a filtered bus, a gap or an invalid section breaks continuity
    if next(groups,None) is not None:raise ValueError('Call groups remain after final trip')

def write(file,records,edition):
    if len(edition)!=32:raise ValueError('Supply the SHA-256 of this immutable edition manifest')
    def put(page):
        struct.pack_into('<I',page,PAGE-4,crc32(memoryview(page)[:-4]));file.write(page)
    file.write(bytes(PAGE))
    total=n=i=0;buf=bytearray(PAGE);last=None
    def flush():
        DATA.pack_into(buf,0,b'BLD1',i+1,n,0);put(buf)
    for rec in records:
        if last is not None and rec[:2]<=last:raise ValueError('Link keys must increase')
        last=rec[:2];LINK.pack_into(buf,DATA.size+n*LINK.size,*rec);total+=1;n+=1
        if n==PER:
            flush();i+=1;n=0;buf=bytearray(PAGE)
    if n:flush();i+=1
    file.seek(0);b=bytearray(PAGE);HEAD.pack_into(b,0,b'BLH1',1,LINK.size,total,i,edition);put(b)
    return total,i

def build(src,dst,edition,also=None):
    allowed=source_policy(src,edition.hex(),also)
    stats=Counter()
    with tempfile.NamedTemporaryFile(dir=dst.parent,delete=False) as f:
        path=Path(f.name)
    try:
        with source(src) as table,path.open('wb') as f:
            total,pages=write(f,links(table,stats,allowed),edition)
        path.replace(dst)
    finally:path.unlink(missing_ok=True)
    return {**stats,'links':total,'data_pages':pages,'bytes':dst.stat().st_size}

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('feed',type=Path);a.add_argument('output',type=Path)
    a.add_argument('--edition',required=True,help='64 hex digits: SHA-256 of the common release manifest')
    profile_options(a)
    args=a.parse_args();print(json.dumps(build(args.feed,args.output,bytes.fromhex(args.edition),args.also),indent=2))
