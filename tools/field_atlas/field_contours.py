#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Add 200 m vector contours in three scenic windows to an offline line layer."""
import argparse
import json
from pathlib import Path
import struct
import zlib
import contourpy
import numpy as np
import rasterio
from rasterio.transform import Affine
from rasterio.warp import reproject,Resampling
import corridor as c
from field_water import HEADER,encode,write

SITES=[('Walensee',9.205,47.120),('Gotthard',8.590,46.605),('Davos',9.822,46.799)]

def contours(folder,lon,lat,radius):
    step=96;x,y=c.xy(lon,lat);k=radius//step
    xs=(x//step+np.arange(-k,k+1))*step;ys=(y//step+np.arange(k,-k-1,-1))*step
    left,top=c.lonlat(xs[0]-step/2,ys[0]+step/2);east,bottom=c.lonlat(xs[-1]+step/2,ys[-1]-step/2)
    t=Affine(step/c.MX,0,left,0,-step/c.MY,top);dem=np.full((len(ys),len(xs)),np.nan,dtype='float32')
    for n in range(int(bottom),int(top)+1):
        for e in range(int(left),int(east)+1):
            with rasterio.open(folder/f'Copernicus_DSM_COG_30_N{n}_00_E{e:03d}_00_DEM.tif') as ds:
                reproject(rasterio.band(ds,1),dem,dst_crs='EPSG:4326',dst_transform=t,dst_nodata=np.nan,
                          init_dest_nodata=False,num_threads=1,resampling=Resampling.average)
    if not np.isfinite(dem).all():raise ValueError('incomplete contour window')
    cg=contourpy.contour_generator(x=xs,y=ys,z=dem,name='serial',line_type='Separate')
    for level in range(200, int(dem.max())+1, 200):
        for line in cg.lines(level):
            if len(line)>1 and np.ptp(line,axis=0).max()>120:yield 3,line.tolist()

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('dem',type=Path);p.add_argument('water',type=Path);p.add_argument('output',type=Path)
    p.add_argument('--radius',type=int,default=12000);p.add_argument('--tolerance',type=int,default=32);a=p.parse_args()
    b=a.water.read_bytes();raw=zlib.decompress(b[4:]);m,chunks,n=HEADER.unpack_from(raw)
    if m!=b'LNS1' or len(raw)!=n+12 or len(raw)!=struct.unpack_from('<I',b)[0]:raise ValueError('water header')
    data=bytearray(raw[12:]);stats={}
    for name,x,y in SITES:
        part,count,n,points=encode(contours(a.dem,x,y,a.radius),a.tolerance)
        if count[3]<5:raise ValueError(name)
        data+=part;chunks+=n;stats[name]={'lines':count[3],'vertices':points}
    size=write(a.output,data,chunks);print(json.dumps(dict(bytes=size,contour_increment=size-len(b),radius_m=a.radius,tolerance_m=a.tolerance,windows=stats)))

if __name__=='__main__':main()
