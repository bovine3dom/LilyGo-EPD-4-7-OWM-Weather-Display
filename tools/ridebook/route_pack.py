#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a paged regional route file. Admit a leg only with close stop anchors and sufficiently dense source geometry."""
import argparse
from array import array
from bisect import bisect_left,bisect_right
from collections import Counter,defaultdict
import csv
import json
from math import cos,hypot,radians
from pathlib import Path
import resource
import struct
import tempfile
import time
from zlib import crc32
from nearby_pack import DESC,PG,PAGE,PAYLOAD
from route_anchors import SECTION,PATTERN,ANCHOR
from route_catalog import POINT,entries,sha

HEAD=struct.Struct('<4sHH32s32sIII') # edition, exact station object SHA, error cm, anchor radius m, max source gap m
SHAPE=struct.Struct('<III') # first vertex, count, length cm
VERT=struct.Struct('<iiI');MARK=struct.Struct('<IB3x');U=struct.Struct('<I')
FAR,SPARSE,OUTSIDE=1,2,4

def wrap(x):return (x+180000000)%360000000-180000000

def row_stream(file,fmt):
    with file.open('rb') as f:
        while data:=f.read(16384*fmt.size):yield from fmt.iter_unpack(data)

def check_files(root,meta):
    for name,row in meta['files'].items():
        if Path(name).name!=name or (root/name).stat().st_size!=row['bytes'] or sha(root/name)!=row['sha256']:
            raise ValueError(f'File differs from the saved build: {name}')

def coordinate(ys,xs,ds,d):
    j=min(len(ds)-1,max(1,bisect_left(ds,d)));i=j-1;t=(d-ds[i])/(ds[j]-ds[i])
    return ys[i]+t*(ys[j]-ys[i]),wrap(xs[i]+t*wrap(xs[j]-xs[i]))

def flags_for(points,stops,ys,xs,ds,bad,radius):
    flags=[];cms=[]
    for stop,d in points:
        if stop not in stops:raise ValueError(f'Missing source platform {stop}')
        lat,lon=stops[stop];flag=0
        if d>ds[-1]:flag=OUTSIDE
        else:
            y,x=coordinate(ys,xs,ds,d)
            if hypot((lat-y)*.11132,wrap(lon-x)*.11132*cos(radians(lat/1e6)))>radius:flag=FAR
        if cms and d<=cms[-1]:raise ValueError('Unordered stored stop distances')
        cms.append(d);flags.append(flag)
    result=[]
    for i,(lo,hi) in enumerate(zip(cms,cms[1:])):
        reason=flags[i]|flags[i+1]
        if not reason&OUTSIDE:
            # Segment j ends at vertex j. A segment that ends at lo lies outside the leg.
            a=bisect_right(ds,lo);b=bisect_left(ds,hi)
            if bad[b+1]!=bad[a]:reason|=SPARSE
        result.append(reason)
    return cms,result+[0]

def pages(output,edition,station,error,radius,gap,tables,extension=b'',*,magic=b'RGP1',data=b'RGD1'):
    h=bytearray(PAGE);HEAD.pack_into(h,0,magic,1,len(tables),bytes.fromhex(edition),bytes.fromhex(station),error*100,radius,gap)
    layout=[];page=1
    for i,(fmt,path) in enumerate(tables):
        size=path.stat().st_size;cap=PAYLOAD//fmt.size;n,rem=divmod(size,fmt.size)
        if rem or n>=2**32:raise ValueError('Route table exceeds format')
        DESC.pack_into(h,HEAD.size+i*DESC.size,page,n,fmt.size,cap);layout.append((page,n,cap));page+=(n+cap-1)//cap
    if page*PAGE>1<<30:raise ValueError('Choose a smaller station region (1 GiB route file limit)')
    ext=HEAD.size+len(tables)*DESC.size
    if len(extension)>PAGE-4-ext:raise ValueError('Route header extension too large')
    h[ext:ext+len(extension)]=extension
    seed=crc32(h[:-4]);U.pack_into(h,PAGE-4,seed)
    with output.open('wb') as out:
        out.write(h)
        for k,((fmt,path),(num,n,cap)) in enumerate(zip(tables,layout)):
            with path.open('rb') as f:
                for i in range(0,n,cap):
                    used=min(cap,n-i);block=f.read(used*fmt.size)
                    if len(block)!=used*fmt.size:raise ValueError('Short route table')
                    p=bytearray(PAGE);PG.pack_into(p,0,data,num,k,used);p[12:12+len(block)]=block
                    U.pack_into(p,PAGE-4,crc32(memoryview(p)[:-4],seed));out.write(p);num+=1
    return {path.name:((n+cap-1)//cap)*PAGE for (_,path),(_,n,cap) in zip(tables,layout)}

def build(src,cat,anc,dst,radius=450,gap=1500):
    start=time.monotonic()
    if any(d.resolve() in (dst.resolve(),*dst.resolve().parents) for d in (src,cat,anc)):raise ValueError('Choose an output outside the source directories')
    if not 1<=radius<=1000 or not 1<=gap<=10000:raise ValueError('Choose supported anchor and source spacing limits')
    cm=json.loads((cat/'catalog.json').read_text());am=json.loads((anc/'anchor-manifest.json').read_text())
    if cm['format']!='nigiri-curve-catalog-v1' or am['format']!='dated-route-anchors-v1' or cm['edition']!=am['edition'] or cm['rail_manifest_sha256']!=am['rail_manifest_sha256'] or sha(src/'rail-manifest.json')!=am['rail_manifest_sha256']:
        raise ValueError('Route sources belong to different builds')
    check_files(cat,cm);check_files(anc,am)
    m=json.loads((src/'rail-manifest.json').read_text());stopfile=src/'stops.txt'
    if sha(stopfile)!=m['files']['stops.txt']['sha256']:raise ValueError('Station coordinates differ from the source')
    with stopfile.open(encoding='utf-8-sig',newline='') as f:
        stops={int(r['stop_id']):(round(float(r['stop_lat'])*1e6),round(float(r['stop_lon'])*1e6)) for r in csv.DictReader(f) if r['location_type'] in ('','0')}
    index=entries(cat);names=(anc/'names.txt').read_text().splitlines();pats=list(row_stream(anc/'patterns.bin',PATTERN))
    by=defaultdict(list);uses=array('I',[0])*len(pats);next_mark=0;reason_counts=Counter()
    for i,(s,first,n) in enumerate(pats):
        if first!=next_mark or n<2 or s>=len(names):raise ValueError('Invalid route pattern')
        by[s].append((i,first,n));next_mark+=n
    if next_mark!=am['anchors']:raise ValueError('Incomplete route anchors')
    for _,_,_,n,p in row_stream(anc/'sections.bin',SECTION):
        if p>=len(pats) or n!=pats[p][2]:raise ValueError('Section and anchor pattern disagree')
        uses[p]+=1
    if len(set(names))!=len(names) or len(names)!=len(by):raise ValueError('Invalid regional shape list')
    dst.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dst.parent,prefix='.route-pages-') as name:
        tmp=Path(name);nv=0;any_valid=0
        with (cat/'points.bin').open('rb') as source,(anc/'anchors.bin').open('rb') as af,(tmp/'marks').open('wb') as marks, \
             (tmp/'shapes').open('wb') as shapes,(tmp/'vertices').open('wb') as verts:
            marks.truncate(next_mark*MARK.size)
            for i,key in enumerate(names):
                startpt,n,length=index[key];source.seek(startpt*POINT.size);data=source.read(n*POINT.size)
                if len(data)!=n*POINT.size:raise ValueError('Short route geometry')
                ys=array('i');xs=array('i');ds=array('I');bad=array('I',[0]);block=bytearray(n*VERT.size)
                for j,(y,x,d,spacing) in enumerate(POINT.iter_unpack(data)):
                    if abs(y)>90000000 or abs(x)>180000000 or (j==0 and (d or spacing)) or (j and (d<=ds[-1] or spacing>d-ds[-1])):
                        raise ValueError('Invalid curve vertex')
                    ys.append(y);xs.append(x);ds.append(d);bad.append(bad[-1]+(spacing>100*gap));VERT.pack_into(block,j*VERT.size,y,x,d)
                if ds[-1]!=length:raise ValueError('Invalid curve length')
                shapes.write(SHAPE.pack(nv,n,length));nv+=n;verts.write(block)
                for pid,at,nc in by[i]:
                    af.seek(at*ANCHOR.size);rows=af.read(nc*ANCHOR.size)
                    if len(rows)!=nc*ANCHOR.size:raise ValueError('Short stop-distance pattern')
                    cms,flags=flags_for(ANCHOR.iter_unpack(rows),stops,ys,xs,ds,bad,radius)
                    marks.seek(at*MARK.size);marks.write(b''.join(MARK.pack(d,q) for d,q in zip(cms,flags)))
                    ct=Counter(flags[:-1]);any_valid+=uses[pid]*(ct[0]>0)
                    for q,num in ct.items():reason_counts[q]+=num*uses[pid]
        tables=[(SECTION,anc/'sections.bin'),(PATTERN,anc/'patterns.bin'),(MARK,tmp/'marks'),(SHAPE,tmp/'shapes'),(VERT,tmp/'vertices')]
        sizes=pages(tmp/'ready',am['edition'],am['station_sha256'],cm['error_m'],radius,gap,tables)
        if sum(reason_counts.values())!=am['legs'].get('anchored',0):raise ValueError('Route leg count mismatch')
        (tmp/'ready').replace(dst)
    return dict(format='RGP1',edition=am['edition'],station_sha256=am['station_sha256'],sha256=sha(dst),bytes=dst.stat().st_size,
                dated_runs=am['dated_runs'],source_sections=am['source_sections'],source_legs=am['legs'],sections_with_some_eligible_geometry=any_valid,
                shapes=len(names),vertices=nv,patterns=len(pats),anchors=next_mark,eligible_legs=reason_counts[0],
                leg_counts_by_flags=dict(sorted(reason_counts.items())),flags={'far_platform':FAR,'sparse_source':SPARSE,'outside_shape':OUTSIDE},
                max_source_gap_m=gap,max_platform_distance_m=radius,simplification_m=cm['error_m'],table_bytes=sizes,
                wall_seconds=round(time.monotonic()-start,2),peak_rss_kib=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ('source','catalog','anchors','output'):p.add_argument(arg,type=Path)
    p.add_argument('--anchor-m',type=int,default=450);p.add_argument('--gap-m',type=int,default=1500)
    a=p.parse_args();print(json.dumps(build(a.source,a.catalog,a.anchors,a.output,a.anchor_m,a.gap_m),indent=2))
