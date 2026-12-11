# SPDX-License-Identifier: GPL-3.0-only
"""Extend the Swiss map along Chiasso–Milano–Genova–Ventimiglia–Nice."""
import argparse
from functools import lru_cache
import hashlib
import json
import math
from pathlib import Path
import pickle
import struct
import sys
import zlib
import numpy as np
from field_lines import SOUTH,controls
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'field_atlas'))
import corridor as c
import national as nat

guides=[(c.xy(*a[1]),c.xy(*b[1])) for line in SOUTH for a,b in zip(controls(line),controls(line)[1:])]
@lru_cache(None)
def corridor(i,j):
    p=((i+.5)*1024,(j+.5)*1024)
    return any(c.segdist(p,a,b)<15500 for a,b in guides)

def merge_shade(*blocks):
    grids=[];step=192
    for b in blocks:
        raw=zlib.decompress(b[4:]);x,y,w,h,ss=struct.unpack_from('<iiIIHxx',raw);assert ss==step
        a=np.frombuffer(raw[20:],dtype='u1').reshape(h,w//4)
        g=np.empty((h,w),dtype='u1')
        for k in range(4):g[:,k::4]=(a>>(6-k*2))&3
        grids.append((x//step,y//step,g))
    x0=min(x for x,_,_ in grids);y0=min(y for _,y,_ in grids)
    w=math.ceil((max(x+g.shape[1] for x,_,g in grids)-x0)/4)*4
    h=max(y+g.shape[0] for _,y,g in grids)-y0;a=np.zeros((h,w),dtype='u1')
    for x,y,g in grids:a[y-y0:y-y0+g.shape[0],x-x0:x-x0+g.shape[1]]=g
    packed=(a[:,::4]<<6)|(a[:,1::4]<<4)|(a[:,2::4]<<2)|a[:,3::4]
    return nat.block(struct.pack('<iiIIHxx',x0*step,y0*step,w,h,step)+packed.tobytes())

def build(cache,out):
    d=cache/'journey';out.parent.mkdir(exist_ok=True,parents=True)
    pos,edges,sta=nat.graph(cache/'national/rail.osm.pbf',False)
    more,links,st=nat.graph(d/'riviera-rail.osm.pbf',False)
    labels=nat.labels(sta,cache/'CH.zip');south_st=[p for p in st if corridor(*nat.grid(p))]
    for cc in ('IT','FR'):
        src=d/f'{cc}.zip'
        if src.is_file():labels.extend(p for p in nat.labels([],src) if corridor(*nat.grid(p)))
    labels.extend(south_st)
    sid=min(pos)-1;ren={}
    def index(n):
        nonlocal sid
        if n>0 and (n not in pos or math.dist(pos[n],more[n])<7):pos.setdefault(n,more[n]);return n
        if n not in ren:ren[n]=sid;pos[sid]=more[n];sid-=1
        return ren[n]
    for (a,b),f in links.items():
        if not any(corridor(*nat.grid(more[k])) for k in (a,b)):continue
        i,j=index(a),index(b);p,q=pos[i],pos[j];dist=math.dist(p,q)
        if not dist:continue
        parts=math.ceil(dist/380);prev=i
        for k in range(1,parts+1):
            cur=j
            if k<parts:cur=sid;sid-=1;pos[cur]=tuple(round(v+(w-v)*k/parts) for v,w in zip(p,q))
            key=tuple(sorted((prev,cur)));edges[key]=min(f,edges.get(key,f));prev=cur
    # Share this exact graph with the host itinerary router.
    with (d/'network.pickle.tmp').open('wb') as file:pickle.dump((pos,edges),file,protocol=4)
    (d/'network.pickle.tmp').replace(d/'network.pickle')
    geo,nt,nv=nat.graph_blob(pos,edges)
    raw=bytearray();nn=0
    for x,y,k,r,s in sorted(set(labels),key=lambda p:(-p[3],p[4],p[0],p[1])):
        text=nat.display(s)
        if text:raw.extend(struct.pack('<iiBBBB',x,y,k,r,len(text),0)+text);nn+=1
    lab=nat.block(raw)
    ref=(cache/'national/field/switzerland.chm').read_bytes();_,_,_,_,_,g,n,_=nat.HEADER.unpack_from(ref)
    south=nat.shade(cache/'national/dem90',(*c.xy(7.05,43.62),*c.xy(9.42,46.14)),192,True)
    rel=merge_shade(south,ref[32+g+n:])
    data=nat.HEADER.pack(b'CHM1',nt,nv,len(edges),nn,len(geo),len(lab),len(rel))+geo+lab+rel
    tmp=out.with_suffix('.tmp');tmp.write_bytes(data);tmp.replace(out)
    info=dict(bytes=len(data),graph=len(geo),names=len(lab),relief=len(rel),nodes=nv,edges=len(edges),labels=nn,
              sha256=hashlib.sha256(data).hexdigest())
    print(json.dumps(info),flush=True);(d/'field-map-sizes.json').write_text(json.dumps(info,indent=2)+'\n')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('cache',type=Path);p.add_argument('output',type=Path)
    a=p.parse_args();build(a.cache,a.output)
