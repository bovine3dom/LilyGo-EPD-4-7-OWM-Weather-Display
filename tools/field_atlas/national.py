# SPDX-License-Identifier: GPL-3.0-only
"""Build a seekable Swiss rail graph, place names and a four-tone relief grid."""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import struct
import unicodedata
from zipfile import ZipFile
import zlib

import numpy as np
import osmium
import corridor as c
from national_extract import RAIL

TILE, MAX_EDGE, ERROR = 1024, 380, 12
HEADER = struct.Struct('<4s7I')
# Include both common paths between each pair of cities. These guides select data.
Z, BA, BE, LU = (8.540, 47.378), (7.589, 47.548), (7.438, 46.949), (8.310, 47.050)
OL, AA = (7.908, 47.351), (8.051, 47.391)
GUIDES = [
    [Z, (8.401,47.404), (8.300,47.397), (8.171,47.390), AA, OL],
    [Z, (8.308,47.476), (8.207,47.480), (8.014,47.508), (7.795,47.551), BA],
    [BA, (7.686,47.522), (7.734,47.485), (7.809,47.462), OL],
    [OL, (7.890,47.306), (7.833,47.269), (7.656,47.199), (7.510,47.073), BE],
    [OL, (7.790,47.213), (7.655,47.180), (7.625,47.059), BE],
    [BE, (7.427,46.881), (7.621,46.878), (7.784,46.940), (7.981,46.923), (8.075,47.057), LU],
    [OL, (7.943,47.291), (7.973,47.185), (8.101,47.162), (8.190,47.085), LU]]
GUIDE_EDGES = [(c.xy(*a),c.xy(*b)) for way in GUIDES for a,b in zip(way,way[1:])]


def region(tile):
    p = tuple((n+.5)*TILE for n in tile)
    return any(c.segdist(p,a,b) <= 12000 + TILE/math.sqrt(2) for a,b in GUIDE_EDGES)


def sdist(p,a,b):
    dx,dy=b[0]-a[0],b[1]-a[1]
    t=max(0,min(1,((p[0]-a[0])*dx+(p[1]-a[1])*dy)/(dx*dx+dy*dy))) if dx or dy else 0
    return (p[0]-a[0]-t*dx)**2 + (p[1]-a[1]-t*dy)**2


def reduce_way(ids, coords, uses):
    # Keep every real junction, including an interior node shared by two ways.
    cuts=[0]+[i for i,n in enumerate(ids[1:-1],1) if uses[n]>1]+[len(ids)-1]
    stack=list(zip(cuts,cuts[1:])); keep=set(cuts)
    while stack:
        l,r=stack.pop()
        if r<=l+1: continue
        a,b=coords[ids[l]],coords[ids[r]]
        err,m=max((sdist(coords[ids[i]],a,b),i) for i in range(l+1,r))
        if err<=ERROR*ERROR:
            if math.dist(a,b)<=MAX_EDGE: continue
            mid=((a[0]+b[0])/2,(a[1]+b[1])/2)
            m=min(range(l+1,r),key=lambda i:math.dist(coords[ids[i]],mid))
        keep.add(m); stack.extend(((l,m),(m,r)))
    return [ids[i] for i in sorted(keep)]


def graph(path,sidings,*,on_way=None,on_shape=None):
    """An optional tag reader can return a sink for directed, simplified edges of each way."""
    ways=[]; uses=Counter(); coords={}; stations=[]
    src=osmium.FileProcessor(path).with_locations('sparse_mem_array')
    for o in src.with_filter(osmium.filter.KeyFilter('railway')):
        k=o.tags.get('railway')
        if o.is_node() and k in ('station','halt') and o.tags.get('name'):
            stations.append((*c.xy(o.location.lon,o.location.lat),0,100 if k=='station' else 90,o.tags['name']))
        if not o.is_way() or k not in RAIL: continue
        svc=o.tags.get('service')
        if not sidings and svc and svc!='crossover': continue
        f=int(o.tags.get('tunnel','no')!='no') | (2 if svc else 0) | (4 if k in ('tram','light_rail') else 0) | (8 if k=='narrow_gauge' or o.tags.get('gauge')=='1000' else 0)
        ids=[]
        for n in o.nodes:
            if not n.location.valid(): raise ValueError(f'missing OSM node {n.ref}')
            if ids and n.ref==ids[-1]: continue
            ids.append(n.ref)
            if n.ref not in coords: coords[n.ref]=c.xy(n.lon,n.lat)
        if len(ids)>1: ways.append((ids,f,on_way(o.tags) if on_way else None)); uses.update(ids)
    edges={}; synth=0; alias={}
    def root(n):
        while n in alias: n=alias[n]
        return n
    for ids,f,emit in ways:
        simple=reduce_way(ids,coords,uses)
        if on_shape:on_shape(ids,simple,coords)
        for a,b in zip(simple,simple[1:]):
            p,q=coords[a],coords[b]
            if p==q:
                a,b=root(a),root(b)
                if a!=b: alias[max(a,b)]=min(a,b)
                continue
            n=math.ceil(math.dist(p,q)/MAX_EDGE); prev=a
            for j in range(1,n+1):
                cur=b
                if j<n:
                    synth-=1;cur=synth;coords[cur]=tuple(round(u+(v-u)*j/n) for u,v in zip(p,q))
                if emit:emit(coords[prev],coords[cur])
                key=tuple(sorted((prev,cur)));edges[key]=min(f,edges.get(key,f));prev=cur
    clean={}
    for (a,b),f in edges.items():
        key=tuple(sorted((root(a),root(b))))
        if key[0]!=key[1]: clean[key]=min(f,clean.get(key,f))
    return coords,clean,stations


def display(s):
    allowed='ÄÖÜäöüéè'
    return ''.join(ch if ord(ch)<127 or ch in allowed else unicodedata.normalize('NFKD',ch).encode('ascii','ignore').decode() for ch in s).strip().encode('latin1')[:38]


# A group of named hills or peaks also has one gazetteer anchor. A missing spot
# height stays separate from a measured elevation of zero.
SUMMITS={'PK','PKS','MT','MTS','HLL','HLLS'}
NO_HEIGHT=-32768

def label_blob(labels):
    raw=bytearray();count=0
    for x,y,k,r,name in sorted(set(labels),key=lambda p:(p[2]==2,-p[3],p[4],p[0],p[1])):
        text=display(name)
        if not text:continue
        if k==2 and r!=NO_HEIGHT:
            suffix=f' {r} m'.encode();text=text[:38-len(suffix)].rstrip()+suffix
        raw.extend(struct.pack('<iiBBBB',x,y,k,r if k!=2 else 0,len(text),0)+text);count+=1
    return block(raw),count

def labels(stations,path):
    out=list(stations)
    with ZipFile(path) as z,z.open(path.stem+'.txt') as fd:
        for line in fd:
            s=line.decode().rstrip('\n').split('\t'); k=s[6]; pop=int(s[14] or 0)
            x,y=c.xy(float(s[5]),float(s[4]))
            if k=='P' and pop>=500 and s[7]!='PPLX':
                rank=min(250,round(75+27*math.log10(pop)));out.append((x,y,1,rank,s[1]))
            if k=='T' and s[7] in SUMMITS and s[1].strip():
                out.append((x,y,2,int(s[15]) if s[15] else NO_HEIGHT,s[1]))
    return out


def uvar(n):
    b=bytearray()
    while n>=128: b.append((n&127)|128);n>>=7
    b.append(n);return b


def block(raw):
    return struct.pack('<I',len(raw))+zlib.compress(raw,9) if raw else b''


def grid(xy):return xy[0]//TILE,xy[1]//TILE


def graph_blob(coords,edges):
    tiles=defaultdict(list)
    for i in {v for e in edges for v in e}: tiles[grid(coords[i])].append(i)
    order=[]
    for t,ids in sorted(tiles.items()):
        ids.sort(key=lambda i:(coords[i][1],coords[i][0],i));order.extend(ids)
    index={v:i for i,v in enumerate(order)};outgoing=defaultdict(list)
    for (a,b),f in edges.items():
        i,j=sorted((index[a],index[b]));outgoing[i].append((j-i)*16+f)
    raw=bytearray()
    for (x,y),ids in sorted(tiles.items()):
        raw.extend(struct.pack('<hhH',x,y,len(ids)))
        for i in ids:
            u,v=coords[i];adj=sorted(outgoing[index[i]])
            raw.extend(struct.pack('<HHB',u%TILE,v%TILE,len(adj)))
            for e in adj: raw.extend(uvar(e))
    return block(raw),len(tiles),len(order)


def shade(folder,extent,step,allow_gaps=False):
    import rasterio
    from rasterio.transform import Affine
    from rasterio.warp import reproject,Resampling
    x0,y0,x1,y1=extent
    # Four cells per byte; pad on the east edge.
    x0=math.floor(x0/step)*step;y0=math.floor(y0/step)*step
    w=math.ceil((x1-x0)/(4*step))*4;h=math.ceil((y1-y0)/step)
    lon,lat=c.lonlat(x0,y0+h*step)
    sw,ne=c.lonlat(x0,y0),c.lonlat(x0+w*step,y0+h*step)
    mat=Affine(step/c.MX,0,lon,0,-step/c.MY,lat)
    dem=np.full((h,w),np.nan,dtype='float32')
    for n in range(math.floor(sw[1]),math.ceil(ne[1])):
        for e in range(math.floor(sw[0]),math.ceil(ne[0])):
            f=folder/f'Copernicus_DSM_COG_30_N{n}_00_E{e:03d}_00_DEM.tif'
            if allow_gaps and not f.is_file():continue
            with rasterio.open(f) as ds:
                reproject(rasterio.band(ds,1),dem,dst_crs='EPSG:4326',dst_transform=mat,dst_nodata=np.nan,
                          init_dest_nodata=False,num_threads=1,resampling=Resampling.average)
    if not allow_gaps and not np.isfinite(dem).all():raise ValueError('incomplete DEM coverage')
    south,east=np.gradient(dem,step);sl=south*south+east*east
    light=(.7071+.5*east+.5*south)/np.sqrt(1+sl)
    tone=np.maximum((light<.64).astype('u1')+(light<.48)+(light<.25),
                    (sl>.27**2).astype('u1')+(sl>.72**2))[::-1]
    bits=(tone[:,::4]<<6)|(tone[:,1::4]<<4)|(tone[:,2::4]<<2)|tone[:,3::4]
    return block(struct.pack('<iiIIHxx',x0,y0,w,h,step)+bits.tobytes())


def build(cache,out,step,sidings,dem):
    out.mkdir(parents=True,exist_ok=True)
    coords,edges,stations=graph(cache/'national/rail.osm.pbf',sidings)
    names=labels(stations,cache/'CH.zip'); report={}
    for name in ('switzerland','journey'):
        subset=edges; places=names
        # The Swiss extract includes some cross-border railways. Shade the Swiss land area and its immediate border.
        extent=(*c.xy(5.88,45.76),*c.xy(10.60,47.83))
        if name=='journey':
            selected={t for t in {grid(p) for p in coords.values()} | {grid(p) for p in names} if region(t)}
            subset={e:f for e,f in edges.items() if any(grid(coords[i]) in selected for i in e)}
            places=[p for p in names if grid(p) in selected]
            xy=[coords[i] for e in subset for i in e];xs,ys=zip(*xy)
            extent=(min(xs)-18000,min(ys)-18000,max(xs)+18000,max(ys)+18000)
        geo,nt,nv=graph_blob(coords,subset);lab,nn=label_blob(places)
        rel=shade(dem,extent,step) if dem else b''
        dest=out/(name+'.chm');tmp=dest.with_suffix('.tmp')
        tmp.write_bytes(HEADER.pack(b'CHM1',nt,nv,len(subset),nn,len(geo),len(lab),len(rel))+geo+lab+rel);tmp.replace(dest)
        report[name]=dict(bytes=dest.stat().st_size,graph_bytes=len(geo),labels_bytes=len(lab),relief_bytes=len(rel),
                          header_bytes=HEADER.size,tiles=nt,nodes=nv,edges=len(subset),labels=nn,relief_cell_m=step if rel else None,
                          sha256=hashlib.sha256(dest.read_bytes()).hexdigest())
        print(name,json.dumps(report[name]),flush=True)
    (out/'sizes.json').write_text(json.dumps(report,indent=2)+'\n')


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('cache',type=Path);p.add_argument('output',type=Path)
    p.add_argument('--dem',type=Path);p.add_argument('--step',type=int,choices=(128,192,256,512),default=256)
    p.add_argument('--sidings',action='store_true'); a=p.parse_args()
    build(a.cache,a.output,a.step,a.sidings,a.dem)
