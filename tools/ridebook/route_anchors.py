#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Join dated card runs back to their original Nigiri sections and share repeated stop-distance patterns."""
import argparse
from collections import Counter
import csv
from itertools import groupby
import json
from math import floor,isfinite
from pathlib import Path
import resource
import struct
import tempfile
import time
from zlib import crc32
from nearby_pack import HEAD,DESC,PG,PAGE,PAYLOAD,RUN
from planet_link_budget import key
from route_catalog import sha

SECTION=struct.Struct('<IIHHI') # vehicle, service, absolute start call, call count, pattern
PATTERN=struct.Struct('<III')   # shape number (in names.txt), first anchor, count
ANCHOR=struct.Struct('<II')     # original platform ID, centimetres on this source shape
U=struct.Struct('<I')

def dated_runs(path,edition):
    with path.open('rb') as f:
        h=f.read(PAGE)
        if len(h)!=PAGE or HEAD.unpack_from(h)[:4]!=(b'RNS2',2,9,bytes.fromhex(edition)) or crc32(h[:-4])!=U.unpack_from(h,PAGE-4)[0]:
            raise ValueError('Use the dated RNS2 file from the same planet edition')
        seed=crc32(h[:-4]);next_page=1;tables=[]
        for i,width in enumerate((4,12,24,4,16,1,20,20,1)):
            pg,n,w,cap=DESC.unpack_from(h,HEAD.size+i*DESC.size)
            if pg!=next_page or w!=width or cap!=PAYLOAD//w:raise ValueError('Invalid dated station table')
            tables.append((pg,n,cap));next_page+=(n+cap-1)//cap
        if path.stat().st_size!=PAGE*next_page:raise ValueError('Incomplete station file')
        pg,n,cap=tables[6];f.seek(pg*PAGE);previous=None;next_call=0
        for i in range(0,n,cap):
            p=f.read(PAGE);used=min(cap,n-i)
            if len(p)!=PAGE or PG.unpack_from(p)!=(b'RNP1',pg,6,used) or crc32(p[:-4],seed)!=U.unpack_from(p,PAGE-4)[0]:
                raise ValueError('Invalid station run page')
            for v,sid,first,s,count,mask,zero in RUN.iter_unpack(p[12:12+used*RUN.size]):
                if count<2 or first!=next_call or zero or s+count-1>65535 or (previous and (v,s)<previous):
                    raise ValueError('Invalid station run boundary')
                previous=(v,s+count-1);next_call+=count
                yield v,s,s+count-1,sid
            pg+=1
        if next_call!=tables[7][1]:raise ValueError('Dated run and call tables disagree')

def extract(src,card,stage,edition):
    names={};patterns={};total=Counter();sections=Counter();legs=Counter();offset=0
    runs=dated_runs(card,edition);run=next(runs,None);cursor=run[1] if run else 0
    with (stage/'sections.bin').open('wb') as out,(stage/'patterns.bin').open('wb') as pats,(stage/'anchors.bin').open('wb') as anchors, \
         (src/'trips.txt').open(encoding='utf-8-sig',newline='') as trips,(src/'stop_times.txt').open('rb') as times:
        tr=csv.reader(trips);h=next(tr);ti,si,ki=map(h.index,('trip_id','service_id','shape_id'))
        ch=times.readline().rstrip(b'\r\n').split(b',')
        if ch[:5]!=[b'trip_id',b'arrival_time',b'departure_time',b'stop_id',b'stop_sequence'] or ch[-1]!=b'shape_dist_traveled':
            raise ValueError('Expected shaped Nigiri stop times')
        groups=groupby(times,lambda b:b.partition(b',')[0])
        for t in tr:
            if not run:break
            tid=t[ti].encode('ascii');v,s=key(tid);gid,g=next(groups,(None,()))
            if gid!=tid:raise ValueError('Unordered Nigiri calls')
            if (v,s)<(run[0],cursor):continue
            if (v,s)!=(run[0],cursor) or int(t[si])!=run[3]:raise ValueError(f'Missing source section for dated run {run} at {cursor}')
            shape=t[ki];reason='anchored' if shape else 'no_shape';n=0;points=bytearray();last=-1
            for row in g:
                if reason=='anchored':
                    value=row.rsplit(b',',1)[1].strip()
                    if not value:reason='missing_stop_distances'
                    else:
                        d=float(value);cm=floor(d*100+.5) if isfinite(d) and 0<=d<=42949672.94 else -1
                        if cm<=last:reason='invalid_stop_distances'
                        else:
                            pi,seq=row.split(b',',5)[3:5]
                            if int(seq)!=n:raise ValueError('Incomplete source call sequence')
                            points.extend(ANCHOR.pack(int(pi),cm));last=cm
                n+=1
            if n<2 or cursor+n-1>run[2]:raise ValueError('Source and dated call ranges disagree')
            sections[reason]+=1;legs[reason]+=n-1
            if reason=='anchored':
                shape_id=names.setdefault(shape,len(names));signature=U.pack(shape_id)+points
                pattern=patterns.get(signature)
                if pattern is None:
                    pattern=len(patterns);patterns[signature]=pattern
                    pats.write(PATTERN.pack(shape_id,offset,n));anchors.write(points);offset+=n
                out.write(SECTION.pack(v,run[3],s,n,pattern))
            cursor+=n-1
            if cursor==run[2]:
                total['dated_runs']+=1;run=next(runs,None);cursor=run[1] if run else 0
        if run is not None:raise ValueError('Shaped GTFS ends before the dated runs')
    (stage/'names.txt').write_text(''.join(n+'\n' for n in names),encoding='ascii')
    return dict(**total,source_sections=dict(sections),legs=dict(legs),shapes=len(names),patterns=len(patterns),anchors=offset)

def build(src,card,out):
    start=time.monotonic();m=json.loads((src/'rail-manifest.json').read_text())
    if m['format']!='nigiri-rail-gtfs-v1' or not m['geometry']:raise ValueError('Supply a shaped passenger-rail subset')
    if out.exists() or out.is_symlink() or src.resolve() in out.resolve().parents:raise ValueError('Choose a new anchor directory outside the source')
    for name in ('trips.txt','stop_times.txt'):
        f=src/name;ref=m['files'][name]
        if f.stat().st_size!=ref['bytes'] or sha(f)!=ref['sha256']:raise ValueError(f'Source table differs from the rail manifest: {name}')
    out.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent,prefix='.anchors-') as tmp:
        stage=Path(tmp)/'ready';stage.mkdir();stats=extract(src,card,stage,m['edition'])
        meta=dict(format='dated-route-anchors-v1',edition=m['edition'],station_sha256=sha(card),rail_manifest_sha256=sha(src/'rail-manifest.json'),**stats)
        meta['files']={p.name:{'bytes':p.stat().st_size,'sha256':sha(p)} for p in sorted(stage.iterdir())}
        (stage/'anchor-manifest.json').write_text(json.dumps(meta,sort_keys=True,indent=2)+'\n');stage.rename(out)
    return dict(**meta,wall_seconds=round(time.monotonic()-start,2),peak_rss_kib=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ('source','station_file','output'):p.add_argument(arg,type=Path)
    a=p.parse_args();print(json.dumps(build(a.source,a.station_file,a.output),indent=2))
