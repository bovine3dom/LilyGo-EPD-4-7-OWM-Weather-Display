#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare independent encoded shorelines with the flash map in two public Riviera windows."""
import argparse
import json
from math import ceil,cos,floor,radians
import mmap
from pathlib import Path
import struct
import sys
import numpy as np
import shapely as sh
from shapely import affinity
from shapely.geometry import LineString,MultiLineString,box
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/field_atlas'))
from mapterhorn_grid import LAT0,LON0,MX,MY

def reference(path):
    b=path.read_bytes();tag,n,size=struct.unpack_from('<4sII',b);assert tag==b'LAK1' and size==len(b);out=[];pos=12
    for _ in range(n):
        x,y,_,_,pts,name,k,anchors=struct.unpack_from('<iiiiIBBH',b,pos);pos+=24+name+4*anchors
        if k&4:out.append(LineString([(x+4*i,y+4*j) for i,j in struct.iter_unpack('<HH',b[pos:pos+4*(pts-3)])]))
        pos+=4*pts
    assert pos==size;return MultiLineString(out)

def shores(path,bounds):
    with path.open('rb') as f,mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as b:
        x0,y0,nx,ny,start=struct.unpack_from('<hhHHI',b,20);out=[];d=16384
        for x in range(max(x0,floor(bounds[0]/d)),min(x0+nx,ceil(bounds[2]/d))):
            for y in range(max(y0,floor(bounds[1]/d)),min(y0+ny,ceil(bounds[3]/d))):
                i=(y-y0)*nx+x-x0;at,n,_=struct.unpack_from('<III',b,(start+i//41)*512+12+12*(i%41))
                if not n:continue
                paths=struct.unpack_from('<H',b,at)[0];at+=5
                for _ in range(paths):
                    k,nn=struct.unpack_from('<BH',b,at);at+=3
                    if k==0:
                        pts=list(struct.iter_unpack('<HH',b[at:at+4*nn]));line=[]
                        for (a,c),(u,v) in zip(pts,pts[1:]):
                            if (a==u and a in (0,d)) or (c==v and c in (0,d)):
                                if len(line)>1:out.append(line)
                                line=[];continue
                            if not line:line.append((d*x+a,d*y+c))
                            line.append((d*x+u,d*y+v))
                        if len(line)>1:out.append(line)
                    at+=4*nn
    return MultiLineString(out)

def check(field,natural,detailed):
    shore=reference(field);result={}
    for key,lon,lat in [('Genova',8.923,44.408),('Ventimiglia',7.606,43.788)]:
        x,y=(lon-LON0)*MX,(lat-LAT0)*MY;chart=(x-4000,y-4000,x+4000,y+4000);wide=(x-8000,y-8000,x+8000,y+8000);k=cos(radians(lat))/cos(radians(LAT0))
        def local(v):return affinity.affine_transform(v,(k,0,0,1,-x*k,-y))
        # Sample each mainland field polyline at the midpoint of each 100 m interval. The local projection corrects east scale.
        pts=[]
        for g in sh.get_parts(local(shore.intersection(box(*chart)))):
            if g.geom_type=='LineString':pts.extend(g.interpolate(t) for t in np.arange(50,g.length,100))
        assert len(pts)>30;v={'field_samples':len(pts)}
        for layer,path in [('natural_earth',natural),('osm_close',detailed)]:
            tree=sh.STRtree(sh.get_parts(local(shores(path,wide))));_,delta=tree.query_nearest(pts,return_distance=True,all_matches=False)
            assert len(delta)==len(pts);v[layer]={f'p{q}_m':round(float(np.percentile(delta,q)),1) for q in (50,95)}
        result[key]=v
    return result
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('field',type=Path);p.add_argument('natural',type=Path);p.add_argument('coast',type=Path);a=p.parse_args();print(json.dumps(check(a.field,a.natural,a.coast),indent=2))
