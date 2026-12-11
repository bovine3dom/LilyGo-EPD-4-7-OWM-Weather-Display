#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Add the Ligurian Sea, islands, lakes and rivers to the existing one-bit field map."""
import argparse
from collections import defaultdict
import hashlib
import json
from math import dist
from pathlib import Path
import struct
import zlib
import osmium
from corridor import xy,lonlat
from field_water import HEADER as LINE,area,simplify,rivers_joined,encode
from lake_shapes import HEAD as LAKE,REC,record
from national import display

# Outer chart bounds in metres, aligned to the encoder's four-metre grid.
W,S=tuple(4*round(v/4) for v in xy(6.979,43.32))
E,N=tuple(4*round(v/4) for v in xy(9.131,44.56))

def sha(b):return hashlib.sha256(b).hexdigest()

def clipped(a,b,box):
    lo,hi=0.,1.;w,s,e,n=box
    for u,v,low,high in ((a[0],b[0],w,e),(a[1],b[1],s,n)):
        d=v-u
        if d==0:
            if u<low or u>high:return None
        else:
            t,z=sorted(((low-u)/d,(high-u)/d));lo=max(lo,t);hi=min(hi,z)
    if lo>=hi:return None
    loc=lambda t:tuple(round(i+(j-i)*t) for i,j in zip(a,b))
    return lo,hi,loc(lo),loc(hi)

class Coast:
    def __init__(self,box):self.box=box;self.out={};self.inc={};self.pts={}
    def edge(self,i,a,j,b):
        pair=clipped(a,b,self.box)
        if pair is None:return
        l,h,p,q=pair;u=i if l==0 else p;v=j if h==1 else q
        if u==v:return
        if self.out.get(u,v)!=v or self.inc.get(v,u)!=u:raise ValueError(f'Branch in directed OSM coast at {p} → {q}')
        self.out[u]=v;self.inc[v]=u;self.pts[u]=p;self.pts[v]=q
    def chains(self):
        todo=dict(self.out);ends=[p for p in self.out if p not in self.inc];paths=[]
        for start in ends+list(self.out):
            if start not in todo:continue
            p=start;line=[self.pts[p]]
            while p in todo:
                p=todo.pop(p);line.append(self.pts[p])
            paths.append(line)
        w,_,e,_=self.box;main=[p for p in paths if p[0]!=p[-1]]
        if len(main)!=1 or main[0][0][0]!=w or main[0][-1][0]!=e:
            raise ValueError(f'Expected one land-left mainland coast from west to east. Open ends: {[(p[0],p[-1]) for p in main]}')
        return main[0],[p for p in paths if p[0]==p[-1]]

def strips(path,step=16384):
    # Cut only at a meridian that crosses the coast once. A winding harbour stays in one strip.
    cuts=defaultdict(list)
    for x in range(path[0][0]+step,path[-1][0],step):
        if any(a[0]==b[0]==x for a,b in zip(path,path[1:])):continue
        hits=[(i,a,b) for i,(a,b) in enumerate(zip(path,path[1:])) if min(a[0],b[0])<=x<max(a[0],b[0])]
        if len(hits)!=1:continue
        i,a,b=hits[0];cuts[i].append((x,round(a[1]+(b[1]-a[1])*(x-a[0])/(b[0]-a[0]))))
    section=[path[0]]
    for i,b in enumerate(path[1:]):
        for p in cuts[i]:
            if section[-1]!=p:section.append(p)
            yield section;section=[p]
        if section[-1]!=b:section.append(b)
    yield section

def quantized(p,tol):
    q=[]
    for x,y in simplify(p,tol):
        v=(round(x/4),round(y/4))
        if not q or v!=q[-1]:q.append(v)
    return q

def cells(book,radius):
    file=book.read_bytes();raw=zlib.decompress(file[8:]);magic,n,width=struct.unpack_from('<4sHH',raw)
    if file[:4]!=b'ZLB1' or magic!=b'JNY1' or width!=68:raise ValueError('Field book')
    centre=set();lines=set()
    for j in range(n):
        at=8+68*j;name=raw[at:at+32].split(b'\0')[0].decode('latin1')
        if name not in ('Ponente','Cote dAzur'):continue
        start,count=struct.unpack_from('<II',raw,at+48);lines.add(name)
        for x,y,_ in struct.iter_unpack('<iif',raw[start:start+12*count]):centre.add((x//1024,y//1024))
    if len(lines)!=2:raise ValueError('Supply both dated Riviera route paths')
    k=radius//1024+1;offset=[(x,y) for x in range(-k,k+1) for y in range(-k,k+1) if x*x+y*y<=k*k]
    return {(x+i,y+j) for x,y in centre for i,j in offset}

def read(src,near):
    coast=Coast((W,S,E,N));rivers=defaultdict(list);lakes=[]
    close=lambda p:(p[0]//1024,p[1]//1024) in near
    for o in osmium.FileProcessor(src).with_locations('sparse_mem_array').with_areas():
        if o.is_way() and (o.tags.get('natural')=='coastline' or o.tags.get('waterway')=='river' and o.tags.get('name')):
            if not all(n.location.valid() for n in o.nodes):raise ValueError(f'Missing water node in OSM way {o.id}')
            pts=[xy(n.lon,n.lat) for n in o.nodes]
            if o.tags.get('natural')=='coastline':
                refs=[n.ref for n in o.nodes]
                for i,(a,b) in enumerate(zip(pts,pts[1:])):coast.edge(refs[i],a,refs[i+1],b)
            if o.tags.get('waterway')=='river' and o.tags.get('name'):
                trail=[]
                for a,b in zip(pts,pts[1:]):
                    if close(a) or close(b):
                        if not trail:trail.append(a)
                        trail.append(b)
                    elif trail:rivers[o.tags['name']].append(trail);trail=[]
                if trail:rivers[o.tags['name']].append(trail)
        if o.is_area() and o.tags.get('waterway')!='riverbank':
            k=o.tags.get('water')
            if not (k in ('lake','reservoir') or k is None and o.tags.get('natural')=='water'):continue
            for ring in o.outer_rings():
                pts=[xy(n.lon,n.lat) for n in ring];m=area(pts)
                if m<50000 or not any(map(close,pts)):continue
                lakes.append((pts,display(o.tags.get('name') or ''),2 if m>=4e6 else 0))
                for hole in o.inner_rings(ring):
                    pts=[xy(n.lon,n.lat) for n in hole]
                    if area(pts)>=2500:lakes.append((pts,b'',3 if m>=4e6 else 1))
    main,islands=coast.chains();lines=[];names=[]
    for name in sorted(rivers):
        valid=[p for p in rivers_joined(rivers[name]) if sum(map(dist,p,p[1:]))>=500]
        if valid:names.append(name);lines.extend((1,p) for p in valid)
    return main,islands,lakes,lines,names

def rings(main,islands,lakes,tol):
    rows=[];seen=set();nshore=0;count=0
    for reach in strips(main):
        q=quantized(reach,tol);nshore+=len(q);a,b=q[0],q[-1];q.extend([(b[0],S//4),(a[0],S//4),a]);count+=1
        rows.append(record(q,b'Mediterranean Sea',6)) # full polygon for the water mask, natural coastline for the stroke
    keep=0
    for p,text,f in [(p,b'',3) for p in islands if area(p)>=2500]+lakes:
        q=quantized(p,tol);key=tuple(sorted(q[:-1]))
        if len(set(q))<3 or key in seen:continue
        seen.add(key);rows.append(record(q,text,f));keep+=1
    return rows,dict(sea_strips=count,shore_vertices=nshore,islands_and_inland_rings=keep)

def build(src,book,base,out,budget):
    lake=(base/'lakes.bin').read_bytes();magic,nb,size=LAKE.unpack_from(lake);off=12
    if magic!=b'LAK1' or size!=len(lake):raise ValueError('Swiss lake header')
    for _ in range(nb):
        *_,n,t,f,a=REC.unpack_from(lake,off)
        if f>3:raise ValueError('Use the Swiss-only source lake rings')
        off+=24+t+4*(n+a)
    if off!=size:raise ValueError('Swiss lake table')
    old=(base/'scenic.bin').read_bytes();raw=zlib.decompress(old[4:]);m,nchunks,sz=LINE.unpack_from(raw)
    if m!=b'LNS1' or sz!=len(raw)-12:raise ValueError('Swiss water lines')
    out.mkdir(parents=True,exist_ok=True)
    main,islands,lakes,lines,names=read(src,cells(book,12000))
    if len(main)<1000 or len(names)<10 or not islands:raise ValueError('Incomplete Riviera source')
    # The fast gesture renderer needs only an open shoreline; its normal pass adds the water fill.
    fast,_,coarse_chunks,coarse_points=encode([(2,p) for p in strips(main)],48)
    for shore_tol,river_tol in [(8,16),(12,16),(16,20),(20,24),(24,32)]:
        rows,counts=rings(main,islands,lakes,shore_tol);extra=b''.join(rows);added,_,chunks,points=encode(lines,river_tol)
        newlake=LAKE.pack(b'LAK1',nb+len(rows),len(lake)+len(extra))+lake[12:]+extra
        newraw=LINE.pack(b'LNS1',nchunks+chunks+coarse_chunks,sz+len(added)+len(fast))+raw[12:]+added+fast
        newlines=struct.pack('<I',len(newraw))+zlib.compress(newraw,9);delta=len(newlake)+len(newlines)-len(lake)-len(old)
        if delta<=budget:break
    else:raise ValueError(f'Last candidate needs {delta} additional bytes; budget {budget}')
    assert newlake[12:len(lake)]==lake[12:] and newraw[12:len(raw)]==raw[12:]
    stats=dict(**counts,rivers=len(names),river_chains=len(lines),river_vertices=points,coast_tolerance_m=shore_tol,
               river_tolerance_m=river_tol,gesture_coast_vertices=coarse_points,gesture_coast_tolerance_m=48,waterway_corridor_m=12000,coastal_bounds=[*lonlat(W,S),*lonlat(E,N)],
               added_bytes=delta,lakes_bytes=len(newlake),scenic_bytes=len(newlines),lakes_sha256=sha(newlake),
               scenic_sha256=sha(newlines),input_sha256=sha(src.read_bytes()),swiss_lakes_sha256=sha(lake),swiss_scenic_sha256=sha(old),
               attribution='© OpenStreetMap contributors · ODbL 1.0; Geofabrik 2026-12-09 Nord-Ovest, Provence-Alpes-Côte d’Azur and Monaco')
    (out/'lakes.bin').write_bytes(newlake);(out/'scenic.bin').write_bytes(newlines)
    (out/'riviera-water.json').write_text(json.dumps(stats,indent=2,ensure_ascii=False)+'\n');print(json.dumps(stats,ensure_ascii=False))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for k in ('hydro','book','swiss','output'):p.add_argument(k,type=Path)
    p.add_argument('--budget',type=int,default=48000);a=p.parse_args();build(a.hydro,a.book,a.swiss,a.output,a.budget)
