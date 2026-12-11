#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare the SD rail reader with source node pairs. Trace example station pairs on their real rail topology."""
import argparse
from collections import defaultdict
import heapq
import json
from math import cos,hypot,radians
from pathlib import Path
import subprocess
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/field_atlas'))
from rail_spool import EDGE

# Source station or map coordinates (longitude, latitude). Bounds include the railway between the platforms.
ISLES={
    'Belfast Grand Central – City Hospital':((-5.958,54.577,-5.921,54.602),(-5.94001,54.59493),(-5.93978,54.58860)),
    'Newry – Dundalk Clarke':((-6.525,53.975,-6.30,54.214),(-6.36253,54.18866),(-6.41252,54.00114)),
    'Edinburgh Waverley – Haymarket':((-3.233,55.936,-3.178,55.962),(-3.1883,55.9520),(-3.21845,55.94581)),
    'Cardiff Central – Queen Street':((-3.192,51.467,-3.154,51.493),(-3.18074,51.47587),(-3.17018,51.48196)),
    'London St Pancras – Kentish Town Thameslink':((-.158,51.521,-.109,51.559),(-.126,51.531),(-.1395,51.5504)),
    'Derry-Londonderry':((-7.328,54.981,-7.298,55.004),),
    'Portrush':((-6.669,55.193,-6.640,55.213),),
    'North Atlantic':((-10.8,58.8,-10.7,58.9),)}
CONTINENT={
    'Zürich HB – Thalwil':((8.49,47.275,8.595,47.39),(8.5403,47.3782),(8.5646,47.2957)),
    'Genova Piazza Principe – Brignole':((8.908,44.398,8.965,44.431),(8.9209,44.4162),(8.9476,44.4068)),
    'Berlin Hbf – Friedrichstraße':((13.358,52.511,13.400,52.533),(13.3694,52.5251),(13.3872,52.5197)),
    'Bruxelles Central – Midi':((4.324,50.825,4.369,50.855),(4.3572,50.8455),(4.3365,50.8355)),
    'Praha hl.n.':((14.427,50.072,14.446,50.091),),'Oslo S':((10.741,59.903,10.769,59.921),),
    'Warszawa Centralna':((20.994,52.219,21.018,52.24),),'Madrid Atocha':((-3.701,40.392,-3.678,40.415),)}
def e5(vals):return tuple(round(v*100000) for v in vals)
def hit(r,e):
    # Integer orientation tests at rectangle sides. This oracle is independent of the C++ parametric clipper.
    w,s,h,n=r;_,_,x,y,u,v,_=e
    if max(x,u)<w or min(x,u)>h or max(y,v)<s or min(y,v)>n:return False
    if (w<=x<=h and s<=y<=n) or (w<=u<=h and s<=v<=n):return True
    # The intervals of both bounding axes already intersect. A rectangle has an intersection
    # with this closed segment if its corners straddle the infinite line of the segment (separating axis theorem).
    a,b=u-x,v-y;lo=hi=a*(s-y)-b*(w-x)
    for X,Y in ((w,n),(h,n),(h,s)):
        d=a*(Y-y)-b*(X-x);lo=min(lo,d);hi=max(hi,d)
    return lo<=0<=hi
def run(probe,path,source,b,mode='detail',limit=150000,dump=True):
    return json.loads(subprocess.check_output([probe,path,source,*map(str,b),mode,str(limit),*(['--dump'] if dump else [])]))
def walk(rows,origin,dest):
    lat=(origin[1]+dest[1])/2; sx=1.1132*cos(radians(lat));sy=1.1132
    def metres(a,b):return hypot((a[0]-b[0])*sx,(a[1]-b[1])*sy)
    xy={};adj=defaultdict(list)
    for i,j,x,y,u,v,f in rows:
        if f&7>1:continue
        for k,pos in ((i,(x,y)),(j,(u,v))):
            if k in xy and xy[k]!=pos:raise ValueError('One OSM node has two coordinates')
            xy[k]=pos
        d=metres((x,y),(u,v));adj[i].append((j,d));adj[j].append((i,d))
    a=e5(origin);b=e5(dest)
    # Start and finish on an actual node within 250 m of each named station point. Penalise platform offset.
    todo=[];cost={};goals={};via={};start={}
    for k,pos in xy.items():
        d=metres(a,pos);f=metres(b,pos)
        if d<=250:
            cost[k]=5*d;via[k]=None;start[k]=d;heapq.heappush(todo,(5*d,k))
        if f<=250:goals[k]=f
    best=float('inf');end=None
    while todo:
        d,i=heapq.heappop(todo)
        if d!=cost[i]:continue
        if d>best:break
        if i in goals and d+5*goals[i]<best:best,end=d+5*goals[i],i
        for j,length in adj[i]:
            new=d+length
            if new<cost.get(j,float('inf')):cost[j]=new;via[j]=i;start[j]=start[i];heapq.heappush(todo,(new,j))
    if end is None:return None
    ids=[];i=end
    while i is not None:ids.append(i);i=via[i]
    distance=sum(metres(xy[i],xy[j]) for i,j in zip(ids,ids[1:]));direct=metres(a,b)
    return dict(rail_metres=round(distance),station_offsets_metres=[round(start[end]),round(goals[end])],
                node_count=len(ids),first_osm_node=ids[-1],last_osm_node=ids[0],straight_line_metres=round(direct))

def check(spool,card,probe,sites,require=False):
    m=json.loads((spool/'spool.json').read_text());source=m['source_sha256'];bb=m['bbox_e5'];boxes={k:e5(v[0]) for k,v in sites.items()}
    select={k:set() for k in sites}
    # Screen each source row once, without using the card index. Fast rejection before the exact test.
    candidates=[(v,select[k]) for k,v in boxes.items()]
    with (spool/'edges.bin').open('rb') as f:
        while batch:=f.read(EDGE.size*32768):
            for row in EDGE.iter_unpack(batch):
                _,_,x,y,u,v,_=row;west,east=(x,u) if x<=u else (u,x);south,north=(y,v) if y<=v else (v,y)
                for rect,out in candidates:
                    w,s,e,n=rect
                    if west<=e and east>=w and south<=n and north>=s and hit(rect,row):out.add(row)
    report=[]
    for site,spec in sites.items():
        b=boxes[site];want=select[site];r=run(probe,card,source,b)
        if r['status']!='ok' or set(map(tuple,r['rows']))!=want or len(r['rows'])!=len(want):raise ValueError(f'{site}: source and tile reader differ')
        mask=run(probe,card,source,b,'overview0')
        if mask['status']!='ok':raise ValueError(site+' overview failed')
        index={(x,y):(step,bytes.fromhex(z)) for x,y,step,z in mask['rows']}
        def visible(x,y):
            step=8192;i=(x+18000000)//step*step-18000000;j=(y+9000000)//step*step-9000000
            if (i,j) not in index:return False
            mx=(x-i)//256;my=(y-j)//256;return index[i,j][1][my*4+mx//8] & (1<<(mx%8))
        points={(a,b1) for _,_,x,y,u,v,f in want if f&7<=1 for a,b1 in ((x,y),(u,v)) if b[0]<=a<=b[2] and b[1]<=b1<=b[3]}
        if not all(visible(*p) for p in points):raise ValueError(site+' overview lost an endpoint')
        row=dict(site=site,bbox_e5=b,unique_source_pairs=len(want),detail_pages=r['cold_pages'],overview_pages=mask['cold_pages'],verified_overview_points=len(points))
        if len(spec)==3:
            path=walk(want,*spec[1:]);row['example_connected_track']=path
            if require and (not path or path['rail_metres']<1 or path['rail_metres']>path['straight_line_metres']*4):raise ValueError(site+' expected connected rail')
        report.append(row)
    return dict(source_sha256=source,source_timestamp=m['source_timestamp'],bbox_e5=bb,reader_bytes=r['reader_bytes'],cases=report)
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for a in ('spool','card','reader'):p.add_argument(a,type=Path)
    p.add_argument('--region',choices=['isles','continent','both'],default='isles');p.add_argument('--require-paths',action='store_true')
    a=p.parse_args();sites=ISLES if a.region=='isles' else CONTINENT if a.region=='continent' else ISLES|CONTINENT
    print(json.dumps(check(a.spool,a.card,a.reader,sites,a.require_paths),indent=2,ensure_ascii=False))
