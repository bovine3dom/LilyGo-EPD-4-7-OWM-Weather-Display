#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the builder and badge reader with a lake, an island and a railway station at a tile seam."""
import argparse
import json
from pathlib import Path
import struct
import subprocess as sp
import sys
import tempfile
from zipfile import ZipFile
import numpy as np
from PIL import Image
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'tools/field_atlas'))
import europe_names as en
import europe_scenery as es

def ll(x,y):return [en.LON0+x/en.MX,en.LAT0+y/en.MY]
def f(x,y,k,c,name,pop='',z='',dem='-9999'):
    lon,lat=ll(x,y);return '\t'.join(['1',name,name,'',str(lat),str(lon),k,c,'CH','','','','','',pop,z,dem,'Europe/Zurich','2026-01-01'])+'\n'
def check(exe,tmp):
    assert en.text('Øvre Ås','Ovre As')==b'Ovre As'
    src=tmp/'allCountries.zip';bounds=(*ll(-12000,-12000),*ll(12000,12000));lake=[(-8000,-4000),(10000,-4000),(10000,7000),(-8000,7000),(-8000,-4000)];island=[(-500,600),(300,600),(300,1100),(-500,1100),(-500,600)]
    with ZipFile(src,'w') as z:z.writestr('allCountries.txt',f(2200,-1000,'S','RSTN','Station')+f(-1500,-1200,'P','PPL','Town','300')+f(1000,1300,'T','HLL','Low hill',z='78')+f(2700,2400,'T','PK','Unnamed height',dem='113')+f(-3800,1000,'H','LK','Blue Lake')+f(0,0,'P','PPLQ','Dead town'))
    db=tmp/'n.sqlite';assert en.build(src,db,bounds)['counts']=={0:1,1:1,2:2,3:1}
    for key in es.SETS:
        features=[]
        if 'lakes' in key:features=[dict(type='Feature',properties={'featurecla':'Lake'},geometry=dict(type='Polygon',coordinates=[[ll(*a) for a in ring] for ring in (lake,island)]))]
        if key=='rivers_europe':features=[dict(type='Feature',properties={'featurecla':'River'},geometry=dict(type='LineString',coordinates=[ll(-4000,-5000),ll(4000,-5000)]))]
        (tmp/('ne_10m_'+key+'.geojson')).write_text(json.dumps(dict(type='FeatureCollection',features=features)))
    pack=tmp/'scenery.bin';rec=es.build(tmp,db,pack,bounds);assert rec['stats']['labels_0']==5
    cams=[('north',12,0,1),('rotated',12,.6,.8),('medium',80,0,1),('overview',220,0,1)]
    obs=sp.run([exe,pack,tmp,'fixture'],input=''.join(f'{n} 0 0 {s} {ux} {uy}\n' for n,s,ux,uy in cams),capture_output=True,check=True,text=True).stdout
    assert 'Low hill 78 m' in obs and 'Station' in obs and 'Town' in obs and ' m\n' in obs and 'Dead town' not in obs
    for n,scale,ux,uy in cams:
        with Image.open(tmp/(n+'-water.pbm')) as im:black=~np.asarray(im.crop((0,0,540,920)).convert('1'),dtype=bool)
        yy,xx=np.mgrid[:920,:540];x=(xx+.5-270)*scale*uy-(yy+.5-460)*scale*ux;y=-(xx+.5-270)*scale*ux-(yy+.5-460)*scale*uy
        wet=(x>=-8000)&(x<=10000)&(y>=-4000)&(y<=7000)&~((x>=-500)&(x<=300)&(y>=600)&(y<=1100))
        stipple=np.zeros_like(wet);r=yy-460
        if scale<160:stipple=(r%13==0)&(((xx-270)+np.trunc(r/13).astype(int)*7)%31<3)
        # Ignore 2 pixels at real boundaries. The artificial cut through the middle stays in the test.
        inside=np.ones_like(wet)
        for a,b in zip(lake+island+[(-4000,-5000)],lake[1:]+[lake[0]]+island[1:]+[island[0],(4000,-5000)]):
            if a==b:continue
            u,v=a;dx=b[0]-u;dy=b[1]-v;t=((x-u)*dx+(y-v)*dy)/(dx*dx+dy*dy);t=np.clip(t,0,1);inside&=(x-u-t*dx)**2+(y-v-t*dy)**2>(2.5*scale+20)**2
        assert np.count_nonzero(((wet&stipple)!=black)&inside)==0,n
    # Damage each nonempty block and keep the directory intact.
    raw=bytearray(pack.read_bytes())
    base=struct.unpack_from('<I',raw,12)[0]
    for p in range(512,base,512):
        for i in range(41):
            off,n,_=struct.unpack_from('<III',raw,p+12+12*i)
            if n:raw[off]^=128
    bad=tmp/'bad';bad.write_bytes(raw);sp.run([exe,bad,tmp,'reject'],input='bad 0 0 12 0 1\n',text=True,check=True)
    return {'native_rotations':2,'zooms':3,'seam':'no synthetic shoreline','island':'dry','bad_payload':'layer withheld'}
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('probe',type=Path);a=p.parse_args()
    with tempfile.TemporaryDirectory() as d:print(json.dumps(check(a.probe.resolve(),Path(d))))
