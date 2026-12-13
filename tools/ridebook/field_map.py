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
    return tile_shade(struct.pack('<iiIIHxx',x0*step,y0*step,w,h,step)+packed.tobytes())


def tile_shade(raw):
    """Keep the original two-bit overview pixels. Decode only visible tiles."""
    x,y,w,h,step=struct.unpack_from('<iiIIH',raw)
    if not w or w%4 or not h or len(raw)!=20+w*h//4:
        raise ValueError('Field shade extent')
    size=128
    pixels=np.frombuffer(raw[20:],dtype='u1').reshape(h,w//4)
    head=struct.pack('<4siiIIHH',b'SHD1',x,y,w,h,step,size)
    offsets=[0]
    body=bytearray()
    for j in range(0,h,size):
        for i in range(0,w//4,size//4):
            part=pixels[j:j+size,i:i+size//4]
            if np.any(part):
                tile=np.zeros((size,size//4),dtype='u1')
                tile[:part.shape[0],:part.shape[1]]=part
                body.extend(zlib.compress(tile.tobytes(),9))
            offsets.append(len(body))
    return head+struct.pack(f'<{len(offsets)}I',*offsets)+body

def field_names(cache,stations):
    labels=nat.labels(stations,cache/'CH.zip')
    for cc in ('IT','FR'):
        src=cache/'journey'/f'{cc}.zip'
        labels.extend(p for p in nat.labels([],src) if corridor(*nat.grid(p)))
    return nat.label_blob(labels)

def replace_names(cache,src,out):
    b=src.read_bytes();magic,t,v,e,count,g,n,s=nat.HEADER.unpack_from(b)
    if magic!=b'CHM1' or len(b)!=32+g+n+s:raise ValueError('field map header')
    old=zlib.decompress(b[36+g:32+g+n]);pos=0;stations=[]
    for _ in range(count):
        x,y,k,r,length,_=struct.unpack_from('<iiBBBB',old,pos);pos+=12
        if k==0:stations.append((x,y,k,r,old[pos:pos+length].decode('latin1')))
        pos+=length
    if pos!=len(old):raise ValueError('field name table')
    lab,nn=field_names(cache,stations);new=nat.HEADER.pack(magic,t,v,e,nn,g,len(lab),s)+b[32:32+g]+lab+b[32+g+n:]
    tmp=out.with_suffix('.tmp');tmp.write_bytes(new);tmp.replace(out)
    print(f'{nn} labels; {len(lab)} name bytes; {len(new)} map bytes')

def build(cache,out):
    d=cache/'journey';out.parent.mkdir(exist_ok=True,parents=True)
    pos,edges,sta=nat.graph(cache/'national/rail.osm.pbf',False)
    more,links,st=nat.graph(d/'riviera-rail.osm.pbf',False)
    lab,nn=field_names(cache,sta+[p for p in st if corridor(*nat.grid(p))])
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
    p.add_argument('--labels-from',type=Path,help='Reuse rail, relief and station coordinates from a CHM1 map')
    a=p.parse_args()
    if a.labels_from:replace_names(a.cache,a.labels_from,a.output)
    else:build(a.cache,a.output)
