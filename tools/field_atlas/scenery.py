# SPDX-License-Identifier: GPL-3.0-only
"""A host-only elevation and summit pack for the country visible from the train."""
import argparse
import hashlib
import json
import math
from pathlib import Path
from zipfile import ZipFile

import numpy as np
import corridor as c

STEP=96
PAD=24000

def build(folder,output,atlas):
    import rasterio
    from rasterio.transform import Affine
    from rasterio.warp import reproject,Resampling
    route=[atlas.nodes[n] for n in atlas.ride];xs,ys=zip(*route)
    x0=STEP*math.floor((min(xs)-PAD)/STEP);top=STEP*math.ceil((max(ys)+PAD)/STEP)
    w=math.ceil((max(xs)+PAD-x0)/STEP);h=math.ceil((top-min(ys)+PAD)/STEP)
    dem=np.full((h,w),np.nan,dtype='float32')
    gx,gy=c.lonlat(x0,top);transform=Affine(STEP/c.MX,0,gx,0,-STEP/c.MY,gy)
    files=[folder/(tile+'.tif') for tile in c.DEMS]+[folder/'CH.zip']
    sha={src['url'].rsplit('/',1)[1]:src['sha256'] for src in atlas.meta['sources']}
    for f in files:
        with f.open('rb') as src:assert hashlib.file_digest(src,'sha256').hexdigest()==sha[f.name],f.name
    for f in files[:-1]:
        with rasterio.open(f) as ds:
            reproject(rasterio.band(ds,1),dem,dst_crs='EPSG:4326',dst_transform=transform,
                      dst_nodata=np.nan,init_dest_nodata=False,num_threads=1,resampling=Resampling.average)
    if not np.isfinite(dem).all():raise ValueError('incomplete scenic DEM coverage')
    peaks=[]
    with ZipFile(files[-1]) as z,z.open('CH.txt') as fd:
        for line in fd:
            s=line.decode().rstrip('\n').split('\t')
            if s[6]!='T' or s[7] not in ('PK','MT'):continue
            x,y=c.xy(float(s[5]),float(s[4]));i=(x-x0)//STEP;j=(top-y)//STEP
            if 0<=i<w and 0<=j<h:
                # The label uses the gazetteer elevation. A missing spot height stays blank.
                peaks.append((x,y,int(s[15]) if s[15] else 0,s[1]))
    meta=dict(x0=x0,top=top,step=STEP,origin=[c.LON0,c.LAT0],sources={p.name:sha[p.name] for p in files},
              credits=[c.GN_CREDIT,c.DEM_CREDIT])
    output.parent.mkdir(parents=True,exist_ok=True)
    with output.with_suffix('.tmp').open('wb') as f:
        np.savez_compressed(f,height=np.rint(dem).astype('<i2'),meta=json.dumps(meta),peaks=json.dumps(sorted(peaks),ensure_ascii=False))
    output.with_suffix('.tmp').replace(output)
    print(f'{w}x{h} at {STEP} m; {len(peaks)} named summits; {output.stat().st_size} host bytes')

class Scenery:
    def __init__(self,path):
        with np.load(path,allow_pickle=False) as data:
            self.z=data['height'].astype(np.float32);self.meta=json.loads(str(data['meta']));self.peaks=json.loads(str(data['peaks']))
        self.x0=self.meta['x0'];self.top=self.meta['top'];self.step=self.meta['step']
        self.south,self.east=np.gradient(self.z,self.step)
    def ground(self,x,y):
        col=np.clip((x-self.x0)/self.step-.5,0,self.z.shape[1]-1.001)
        row=np.clip((self.top-y)/self.step-.5,0,self.z.shape[0]-1.001)
        i=col.astype(np.int32);j=row.astype(np.int32);a=col-i;b=row-j
        h=(1-b)*((1-a)*self.z[j,i]+a*self.z[j,i+1])+b*((1-a)*self.z[j+1,i]+a*self.z[j+1,i+1])
        return h,self.east[j,i],self.south[j,i]
    def summit_labels(self,box,cx,cy,scale,visible):
        ranks=[];x0,y0,x1,y1=box
        valley,_,_=self.ground(np.asarray(cx),np.asarray(cy))
        for x,y,z,name in self.peaks:
            if x0<=x<=x1 and y0<=y<=y1 and visible(x,y):
                if not z:continue
                dist=math.hypot(x-cx,y-cy)
                # Favour a high face close to the train as well as a distant high summit.
                rank=z+3000*math.atan2(max(0,z-valley),max(600,dist))-.04*dist
                ranks.append((rank,(x,y,3,750000+int(rank),f'{name} {z} m')))
        # Reserve space for towns, route and lakes. Thin adjacent summits first.
        out=[]
        for _,p in sorted(ranks,reverse=True):
            if all(math.dist(p[:2],q[:2])>84*scale for q in out):out.append(p)
            if len(out)==9:break
        return out

if __name__=='__main__':
    from pack import Atlas
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('cache',type=Path);p.add_argument('atlas',type=Path);p.add_argument('output',type=Path)
    a=p.parse_args();build(a.cache,a.output,Atlas(a.atlas))
