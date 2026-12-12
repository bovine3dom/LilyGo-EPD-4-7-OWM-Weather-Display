#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare a dated planet train with the directed OSM paths in the field book. Host replay."""
import argparse
from bisect import bisect_left
from collections import Counter,defaultdict
from dataclasses import dataclass
from datetime import date
import gzip
import json
from math import cos,hypot,radians
from pathlib import Path
import struct
import sys
import zlib
from nearby_pack import masks,utcday
from route_catalog import sha
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'field_atlas'))
from corridor import lonlat

DIR=struct.Struct('<32s4i5I');PT=struct.Struct('<iif');STOP=struct.Struct('<IiiiH');RUN=struct.Struct('<IIHHB');CALL=struct.Struct('<BBHH')

def number(label):
    p=label.upper().split()
    return (p[-1],p[:-1]) if p and p[-1].isascii() and p[-1].isdecimal() and len(p[-1])>=3 else ('',[])

def distance(a,b):
    return hypot((a[1]-b[1])*111320,(a[0]-b[0])*111320*cos(radians((a[1]+b[1])/2)))

class RailPath:
    def __init__(self,title,points):
        self.title=title;self.xy=[(x,y) for x,y,_ in points];self.d=[d for _,_,d in points]
        if len(points)<2 or self.d[0]!=0 or any(not a<b for a,b in zip(self.d,self.d[1:])):raise ValueError('Field path distance order')
    def point(self,metres):
        if not -.51<=metres<=self.d[-1]+.51:raise ValueError('Field anchor outside rail path')
        d=min(self.d[-1],max(0,metres));j=max(1,bisect_left(self.d,d));a,b=self.xy[j-1:j+1];t=(d-self.d[j-1])/(self.d[j]-self.d[j-1])
        return lonlat(a[0]+t*(b[0]-a[0]),a[1]+t*(b[1]-a[1]))

def pilot_path(book):
    b = book.read_bytes()
    magic, version, count = struct.unpack_from('<4sHH', b)
    if (magic, version) == (b'FATL', 1):
        for tag, start, size, crc in struct.iter_unpack('<4sIII', b[8:8+16*count]):
            if tag != b'PATH':
                continue
            path = b[start:start+size]
            if len(path) != size or zlib.crc32(path) != crc:
                break
            pts = [(round(x), round(y), d) for x, y, d in struct.iter_unpack('<fff', path)]
            return RailPath('Zürich-Chur', pts), crc
    raise ValueError('pilot route')


@dataclass(frozen=True)
class Leg:
    line:int; start:int; end:int; label:str
    first:tuple; last:tuple # lon/lat on the directed field railway
    first_name:str;last_name:str

def field_index(path,low,high,*,label=None):
    file=path.read_bytes()
    if len(file)<9 or file[:4]!=b'ZLB1' or not 0<struct.unpack_from('<I',file,4)[0]<=1600000:raise ValueError('Supply a field journey book')
    raw=zlib.decompress(file[8:]);magic,n,width=struct.unpack_from('<4sHH',raw)
    if len(raw)!=struct.unpack_from('<I',file,4)[0] or magic!=b'JNY1' or width!=DIR.size:raise ValueError('Invalid field book')
    paths=[];witnesses=defaultdict(set)
    for i in range(n):
        title,*_,off,np,table,size,expected=DIR.unpack_from(raw,8+i*DIR.size)
        line=RailPath(title.partition(b'\0')[0].decode('latin1'),list(PT.iter_unpack(raw[off:off+np*PT.size])));paths.append(line)
        b=zlib.decompress(raw[table:table+size]);nd,ns,nr,nc,nz=struct.unpack_from('<5H',b,24)
        sa=34+8*nd;ra=sa+STOP.size*ns;pa=ra+RUN.size*nr;ta=pa+CALL.size*nc
        if len(b)!=expected or b[:4]!=b'RDT1' or zlib.crc32(b[8:])!=struct.unpack_from('<I',b,4)[0] or ta+nz!=len(b):raise ValueError('Invalid dated field timetable')
        zeros=[t for t,_ in struct.iter_unpack('<II',b[34:sa])];stops=list(STOP.iter_unpack(b[sa:ra]));chain=[s[1] for s in stops];st=[line.point(d) for d in chain]
        calls=list(CALL.iter_unpack(b[pa:ta]));text=b[ta:];names=[text[s[-1]:text.index(0,s[-1])].decode('latin1') for s in stops]
        for mask,base,first,nm,count in RUN.iter_unpack(b[ra:pa]):
            tag=text[nm:text.index(0,nm)].decode('latin1');num,_=number(tag)
            if not num or (label is not None and tag!=label):continue
            seq=calls[first:first+count]
            for k,zero in enumerate(zeros):
                if not mask>>k&1 or zero+base+seq[-1][3]<low or zero+base+seq[0][2]>high:continue
                for (a,af,_,ad),(z,zf,za,_) in zip(seq,seq[1:]):
                    dep=zero+base+ad;arr=zero+base+za
                    if not low<=dep<arr<=high or (af|zf)&3 or abs(chain[a]-chain[z])<100:continue
                    witnesses[num,dep,arr].add(Leg(i,chain[a],chain[z],tag,st[a],st[z],names[a],names[z]))
    return paths,witnesses

def choose(candidates,label,a,b,radius=450):
    num,kind=number(label);valid={}
    for w in candidates:
        wn,wkind=number(w.label)
        if not num or wn!=num or (kind and wkind and kind!=wkind):continue
        error=max(distance(a,w.first),distance(b,w.last))
        if error<=radius:valid.setdefault((w.line,w.start,w.end),(w,error))
    if len(valid)==1:return next(iter(valid.values()))
    return None,'ambiguous path' if valid else 'unmatched'

def check(region,book,day,vehicles=()):
    m=json.loads((region/'region.json').read_text());d=utcday(day);zero=d*86400
    active=masks(region,m['services'],d,1);paths,index=field_index(book,zero,zero+m['max_seconds']);wanted=set(vehicles)
    with gzip.open(region/'places.json.gz','rt') as f:raw=json.load(f)
    places={int(k):((x/1e5,y/1e5),raw['names'][p]) for k,(p,y,x) in raw['platforms'].items()};del raw
    counts=Counter();lines=Counter();used=set();detail=[]
    with gzip.open(region/'runs.jsonl.gz','rt') as f:
        for record in f:
            v,section,cal,calls=json.loads(record)
            if not active[cal]:continue
            for i,(l,r) in enumerate(zip(calls,calls[1:])):
                num,_=number(l[4]);src=places[l[0]];dst=places[r[0]]
                if not num or r[1]<=l[2] or 5 in (l[3],r[3]):continue
                k=(num,zero+l[2],zero+r[1]);w,err=choose(index.get(k,()),l[4],src[0],dst[0]);state='field rail' if w else err;counts[state]+=1
                row=dict(vehicle=v,section=section,call=i,label=l[4],departure_utc=k[1],arrival_utc=k[2],start=src[1],end=dst[1],status=state) if v in wanted else None
                if w:
                    p=paths[w.line];used.add((v,section));lines[p.title]+=1
                    if row is not None:
                        lon,lat=p.point((w.start+w.end)/2)
                        row.update(field_line=p.title,field_label=w.label,field_start_m=w.start,field_end_m=w.end,
                                   worst_platform_to_rail_m=round(err,1),midpoint_latlon=[round(lat,6),round(lon,6)])
                if row is not None:detail.append(row)
    return dict(edition=m['edition'],source_service_day=day.isoformat(),field_sha256=sha(book),
                match_rule='Adjacent numbered passenger calls, exact dated UTC departure and arrival, both platforms within 450 m of one directed field rail leg.',
                counts=dict(counts),matched_runs=len(used),matched_legs_by_field_line=dict(sorted(lines.items())),selected=detail)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('region',type=Path);p.add_argument('book',type=Path);p.add_argument('day',type=date.fromisoformat)
    p.add_argument('--vehicle',type=int,action='append',default=[],help='include each tested leg of this source vehicle in the report')
    a=p.parse_args();print(json.dumps(check(a.region,a.book,a.day,a.vehicle),indent=2,ensure_ascii=False))
