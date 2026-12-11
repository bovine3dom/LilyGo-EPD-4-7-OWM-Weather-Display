#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Make a small line layer from OSM lake rings, islands and named rivers."""
import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import struct
import zlib
import osmium
from corridor import xy

HEADER=struct.Struct('<4sII');CHUNK=struct.Struct('<iiHHHBB');UNIT=4

def area(p):
    return abs(sum(a*d-b*c for (a,b),(c,d) in zip(p,p[1:])))/2

def simplify(p,tol):
    keep={0,len(p)-1};todo=[(0,len(p)-1)]
    while todo:
        l,r=todo.pop()
        if r-l<2:continue
        a,b=p[l];dx=p[r][0]-a;dy=p[r][1]-b;d=dx*dx+dy*dy;worst=tol*tol;ix=None
        for i in range(l+1,r):
            x,y=p[i][0]-a,p[i][1]-b;t=min(1.,max(0.,(x*dx+y*dy)/d)) if d else 0.
            err=(x-t*dx)**2+(y-t*dy)**2
            if err>worst:worst=err;ix=i
        if ix is not None:keep.add(ix);todo.extend(((l,ix),(ix,r)))
    return [p[i] for i in sorted(keep)]

def rivers_joined(ways):
    ends=defaultdict(list)
    for i,way in enumerate(ways):
        ends[way[0]].append(i);ends[way[-1]].append(i)
    used=set()
    def chain(i,start):
        p=[]
        while i not in used:
            used.add(i);w=ways[i];w=w if w[0]==start else w[::-1]
            p.extend(w if not p else w[1:]);start=w[-1];others=ends[start]
            if len(others)!=2:break
            i=others[1] if others[0]==i else others[0]
        return p
    for end,items in ends.items():
        if len(items)!=2:
            for i in items:
                if i not in used:yield chain(i,end)
    for i,w in enumerate(ways):
        if i not in used:yield chain(i,w[0])

def features(src):
    rivers=defaultdict(list)
    proc=osmium.FileProcessor(src).with_locations('sparse_mem_array').with_areas()
    for o in proc:
        if o.is_way() and o.tags.get('waterway')=='river' and o.tags.get('name'):
            if len(o.nodes)>1 and all(n.location.valid() for n in o.nodes):
                rivers[o.tags['name']].append([xy(n.lon,n.lat) for n in o.nodes])
        if not o.is_area() or o.tags.get('waterway')=='riverbank':continue
        k=o.tags.get('water');natural=o.tags.get('natural')
        if k not in ('lake','reservoir') and not (k is None and natural=='water'):continue
        for outer in o.outer_rings():
            p=[xy(n.lon,n.lat) for n in outer];m2=area(p)
            if m2<250000:continue
            kind=2 if m2>=4e6 else 0
            yield kind,p
            for ring in o.inner_rings(outer):
                p=[xy(n.lon,n.lat) for n in ring]
                if area(p)>=10000:yield kind,p
    for w in rivers.values():
        yield from ((1,p) for p in rivers_joined(w) if sum(math.dist(a,b) for a,b in zip(p,p[1:]))>=500)

def varint(out,n):
    n=n*2 if n>=0 else -2*n-1
    while n>=128:out.append(128+(n&127));n>>=7
    out.append(n)

def encode(lines,tol):
    data=bytearray();count=Counter();chunks=points=0
    for kind,p in lines:
        p=[(round(x/UNIT),round(y/UNIT)) for x,y in simplify(p,tol)]
        if len(p)<(2 if kind in (1,3) else 4):continue
        count[kind]+=1
        for pos in range(0,len(p)-1,47):
            q=p[pos:pos+48];xs,ys=zip(*q);x=min(xs);y=min(ys);payload=bytearray();a,b=x,y
            for u,v in q:varint(payload,u-a);varint(payload,v-b);a,b=u,v
            data+=CHUNK.pack(x,y,max(xs)-x,max(ys)-y,len(payload),len(q),kind)+payload
            chunks+=1;points+=len(q)
    return data,count,chunks,points

def write(out,data,chunks):
    raw=HEADER.pack(b'LNS1',chunks,len(data))+data
    blob=struct.pack('<I',len(raw))+zlib.compress(raw,9);out.with_suffix('.tmp').write_bytes(blob);out.with_suffix('.tmp').replace(out)
    return len(blob)

def build(src,out,tol):
    data,count,chunks,points=encode(features(src),tol)
    if not chunks or not count[1] or not count[2]:raise ValueError('incomplete water input')
    print(json.dumps(dict(bytes=write(out,data,chunks),decoded=len(data)+12,chunks=chunks,vertices=points,rings=count[0]+count[2],river_lines=count[1],tolerance_m=tol)))

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('source',type=Path);a.add_argument('output',type=Path);a.add_argument('--tolerance',type=int,default=16)
    args=a.parse_args();build(args.source,args.output,args.tolerance)
