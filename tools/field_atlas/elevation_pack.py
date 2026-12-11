#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Bake two seekable elevation levels from cached Copernicus tiles for the field map."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import struct
import sys
import zlib
import numpy as np
import rasterio
from rasterio.transform import Affine
from rasterio.warp import reproject,Resampling
import corridor as c
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'ridebook'))
from field_lines import LINES,controls

SIDE=12288; STEP=96;HEAD=struct.Struct('<4sHH6I');ENTRY=struct.Struct('<hhBBHIII');VOID=-32768

def box(w,s,e,n):
    x,y=c.xy(w,s);xx,yy=c.xy(e,n)
    return {(i,j) for i in range(x//SIDE,xx//SIDE+1) for j in range(y//SIDE,yy//SIDE+1)}

def mosaic(cache,tiles):
    x0=min(i for i,j in tiles)*SIDE;y0=min(j for i,j in tiles)*SIDE
    x1=(1+max(i for i,j in tiles))*SIDE;y1=(1+max(j for i,j in tiles))*SIDE
    # Each tile has a common row and column of vertices with its neighbours.
    lon,lat=c.lonlat(x0-STEP/2,y1+STEP/2);trans=Affine(STEP/c.MX,0,lon,0,-STEP/c.MY,lat)
    dem=np.full(((y1-y0)//STEP+1,(x1-x0)//STEP+1),np.nan,dtype='float32')
    sources=sorted((cache/'national/dem90').glob('*.tif'))+sorted(cache.glob('Copernicus_DSM_COG_10_*_DEM.tif'))
    for path in sources:
        with rasterio.open(path) as src:
            reproject(rasterio.band(src,1),dem,dst_crs='EPSG:4326',dst_transform=trans,dst_nodata=np.nan,
                      init_dest_nodata=False,num_threads=1,resampling=Resampling.average)
    return np.where(np.isfinite(dem),np.rint(dem/4),VOID).astype('<i2')[::-1],x0,y0,[p.name for p in sources]

def encoded(a):
    u=a.astype('int32');u[:,1:]-=a[:,:-1].astype('int32');u=u.astype('<i2').astype('int32');s=(2*u)^(u>>31)
    raw=(s&255).astype('u1').tobytes()+(s>>8).astype('u1').tobytes()
    return zlib.compress(raw,9)

def write(path,rows):
    data=bytearray();index=bytearray();off=HEAD.size+ENTRY.size*len(rows)
    for (x,y),(n,b) in sorted(rows.items()):
        index+=ENTRY.pack(x,y,n,4,0,off+len(data),len(b),zlib.crc32(b));data+=b
    head=HEAD.pack(b'ELV1',1,SIDE,len(rows),off+len(data),zlib.crc32(index),zlib.crc32(data),0x43484731,0)
    tmp=path.with_suffix('.tmp');tmp.write_bytes(head+index+data);tmp.replace(path)
    return {'bytes':path.stat().st_size,'tiles':len(rows),'levels':{SIDE//n:sum(level==n for level,_ in rows.values()) for n in sorted({v[0] for v in rows.values()})},'sha256':hashlib.sha256(path.read_bytes()).hexdigest()}

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('cache',type=Path);p.add_argument('output',type=Path);a=p.parse_args();a.output.mkdir(exist_ok=True,parents=True)
    tiles=box(5.88,45.76,10.60,47.83)|box(7.05,43.62,9.42,46.14);dem,x0,y0,sources=mosaic(a.cache,tiles)
    guides=[list(map(lambda p:c.xy(*p),c.GUIDE))]+[[c.xy(*v) for _,v in controls(line)] for line in LINES]
    edges=[(p,q) for guide in guides for p,q in zip(guide,guide[1:])];order=sorted(tiles,key=lambda ij:(min(c.segdist((SIDE*(ij[0]+.5),SIDE*(ij[1]+.5)),p,q) for p,q in edges),ij))
    base={};detail={};high={};coarse={}
    for t in order:
        i,j=t;x=(i*SIDE-x0)//STEP;y=(j*SIDE-y0)//STEP;a0=dem[y:y+129,x:x+129]
        if (a0!=VOID).sum()<64:continue
        base[t]=(32,encoded(a0[::4,::4]));coarse[t]=(64,encoded(a0[::2,::2]));high[t]=(128,encoded(a0))
    used=32+sum(20+len(b) for _,b in base.values());fine=32
    for t in order:
        if t not in base:continue
        diff=len(coarse[t][1])-len(base[t][1]);size=20+len(high[t][1]);
        if used+diff<=2400000:base[t]=coarse[t];used+=diff
        if fine+size<=0x360000:detail[t]=high[t];fine+=size
    report={'core':write(a.output/'terrain.bin',base),'detail':write(a.output/'terrain-detail.bin',detail),'sources':sources,'samples_m':{}}
    for name,p in [('Murg',(9.21,47.11)),('Chur',(9.53,46.85)),('Arth',(8.55,47.05)),('Davos',(9.82,46.80)),('Lugano',(8.95,46.00)),('Basel',(7.59,47.55)),('Milano',(9.205,45.486)),('Genova',(8.92,44.42)),('Ventimiglia',(7.61,43.79)),('Nice',(7.26,43.70))]:
        t=tuple(v//SIDE for v in c.xy(*p));row=detail.get(t,base.get(t));report['samples_m'][name]=SIDE//row[0] if row else None
    (a.output/'terrain-sizes.json').write_text(json.dumps(report,indent=2)+'\n');print({k:v for k,v in report.items() if k!='sources'})
if __name__=='__main__':main()
