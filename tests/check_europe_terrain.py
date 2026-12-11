#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check the elevation codec, device reader, card edition and actual Mapterhorn samples. All inputs are local."""
import argparse
from functools import lru_cache
import hashlib
import io
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib
import numpy as np
from PIL import Image
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'tools/field_atlas'))
import card
from mapterhorn_grid import chart,source_box,SIDE,LON0,LAT0,MX,MY
from mapterhorn_extract import Source,ranges
import mapterhorn_pack as pack
from font import Font
from terrain_detail_plan import plan as detail_plan


def samples(probe,path,points,rc=0):
    p=subprocess.run([probe,'samples',path],text=True,input=''.join('%s %s %s %s\n'%s for s in points),capture_output=True)
    assert p.returncode==rc,(p.returncode,p.stderr);return [None if s=='void' else int(s) for s in p.stdout.splitlines()]


def sources():
    class Reply(io.BytesIO):
        def __init__(self,status,span,tag):super().__init__(b'x');self.status=status;self.headers={'ETag':tag,'Content-Range':span}
    class Direct:
        def __init__(self,*args):self.args=args
        def open(self,req,timeout):assert req.get_header('Range')=='bytes=0-0';return Reply(*self.args)
    s=Source();s.direct=Direct(206,'bytes 0-0/123','"e"');assert s.get(0,1)==b'x'
    for args in [(200,'bytes 0-0/123','"e"'),(206,'bytes 0-1/123','"e"'),(206,'bytes 0-0/123','"f"'),(206,'bytes 0-0/122','"e"')]:
        s.direct=Direct(*args)
        try:s.get(0,1)
        except ValueError:pass
        else:raise AssertionError(args)
    assert list(ranges([(10,4),(24,2),(10,4),(5024,3)]))==[(10,26,[(10,4),(24,2)]),(5024,5027,[(5024,3)])]
    h=pack.heights(np.array([[[127,255,128,255],[128,0,0,255],[128,0,64,255],[200,0,0,0]]],dtype='u1'))
    assert h[0,:3].tolist()==[-.5,0,.25] and math.isnan(h[0,3])


def detail_windows():
    p=detail_plan();w,s,e,n=chart(p['bbox']);windows=p['windows']
    baseline=json.loads((ROOT/'examples/field-atlas/europe/terrain-edition.json').read_bytes())['terrain']
    assert p['grid_tiles']==baseline['tile_count'] and p['height_step_chart_m']==96 and p['close_shade_step_chart_m']==32
    for y in range(s,n):
        spans=sorted((a,b) for r in windows for a,j,b,k in [r['chart_tiles_wsen_exclusive']] if j<=y<k)
        assert spans[0][0]==w and spans[-1][1]==e and all(a[1]==b[0] for a,b in zip(spans,spans[1:]))
    for r in windows:
        a,j,b,k=chart(r['output_bbox']);assert [a,j,b,k]==r['chart_tiles_wsen_exclusive']
        assert chart(r['source_bbox'])==(a-1,j-1,b+1,k+1) and r['source_tile_addresses']<=40000
    assert p['raw_relief_bytes']==p['grid_tiles']*(129*129*2+384*384//4)


def make_source(folder):
    bbox=[8.10,46.6,9.7,47.55];zoom=8;box=source_box(bbox,zoom);w,n,e,s=box
    tiles={};folder.mkdir();(folder/'tiles').mkdir();(folder/'attribution.json').write_bytes(b'[]')
    for y in range(n,s+1):
        for x in range(w,e+1):
            yy,xx=np.mgrid[:512,:512];v=(32768<<8)+((xx+512*x)*13-(yy+512*y)*17)%(1600<<8)-(120<<8)
            if x==w and y==n:tiles[f'{x},{y}']=None;continue
            v=np.where(xx+512*x>(8.64+180)/360*(512<<zoom),v,32768<<8);img=np.empty((512,512,4),dtype='u1')
            img[:,:,0]=v>>16;img[:,:,1]=v>>8;img[:,:,2]=v;img[:,:,3]=np.where((xx<3)&(yy>350),0,255)
            buf=io.BytesIO();Image.fromarray(img).save(buf,'WEBP',lossless=True,exact=True);data=buf.getvalue();d=hashlib.sha256(data).hexdigest()
            (folder/'tiles'/(d+'.webp')).write_bytes(data);tiles[f'{x},{y}']=d
    ident=dict(bbox=bbox,zoom=zoom,credits_sha256=card.digest(folder/'attribution.json'))
    (folder/'source.json').write_text(json.dumps(dict(identity=ident,tiles=tiles)));return bbox


def oracle(folder):
    src=json.loads((folder/'source.json').read_bytes());world=512*(1<<src['identity']['zoom'])
    @lru_cache(maxsize=12)
    def image(key):
        d=src['tiles'][key]
        if d is None:return None
        with Image.open(folder/'tiles'/(d+'.webp')) as im:return im.convert('RGBA')
    def height(x,y):
        lon=LON0+x/MX;lat=LAT0+y/MY
        px=(lon+180)/360*world-.5;py=(1-math.log(math.tan(math.pi/4+math.radians(lat)/2))/math.pi)*world/2-.5
        u,v=math.floor(px),math.floor(py);value=0
        for i,j in [(0,0),(1,0),(0,1),(1,1)]:
            a,b=u+i,v+j;im=image(f'{a//512},{b//512}');weight=(1-abs(px-a))*(1-abs(py-b))
            if weight<1e-12:continue
            if im is None:return None
            r,g,k,alpha=im.getpixel((a%512,b%512));z=256*r+g+k/256-32768
            if alpha==0 or not -12000<=z<=9600:return None
            value+=weight*z
        return value
    return height


def fixture(tmp,probe):
    folder=tmp/'source';bbox=make_source(folder);target=tmp/'test.egd';r=pack.pack(folder,target,16,1);x,y,xx,yy=chart(bbox)
    assert r['tile_count']>41 and r['encoded'] and r['all_void'] and r['constant'],r
    points=[(a,b,i,j) for a in range(x,xx) for b in range(y,yy) for i in [0,5,16] for j in [0,7,16]]
    h=oracle(folder);expected=[h(a*SIDE+i*768,b*SIDE+j*768) for a,b,i,j in points];got=samples(probe,target,points)
    for z,actual in zip(expected,got):assert (z is None and actual is None) or (z is not None and actual is not None and abs(z-actual)<=2.001),(z,actual)
    assert samples(probe,target,[(xx,y,0,0),(x,yy,0,0),(x-1,y,0,0)])==[None]*3
    blob=bytearray(target.read_bytes());bad=tmp/'bad.egd'
    def variant(pos):b=blob.copy();b[pos]^=16;bad.write_bytes(b)
    variant(32);samples(probe,bad,[],rc=2)
    p0=next(p for p in points if p[2:]==(0,0) and (p[1]-y)*(xx-x)+p[0]-x<41 and got[points.index(p)] is not None)
    p1=next(p for p in points if p[2:]==(0,0) and (p[1]-y)*(xx-x)+p[0]-x>=41 and got[points.index(p)] is not None)
    variant(512+10);assert samples(probe,bad,[p0,p1])==[None,got[points.index(p1)]]
    def entry(a,b):
        ix=(b-y)*(xx-x)+a-x;return 512*(1+ix//41)+12+(ix%41)*12
    p2=next(p for p,g in zip(points,got) if g is not None and struct.unpack_from('<H',blob,entry(*p[:2])+8)[0])
    off,=struct.unpack_from('<I',blob,entry(*p2[:2]));variant(off);assert samples(probe,bad,[p2])==[None]
    bad.write_bytes(blob[:-1]);samples(probe,bad,[],rc=2)
    # The canonical manifest parser must recover the same object as the installer and reject a changed envelope.
    layer={'bytes':len(blob),'sha256':r['sha256']};record={'format':1,'generation':7,'layers':{'europe-terrain':layer,'other':layer}}
    m=tmp/'edition.json'
    def edition(body,rc):m.write_bytes(body);p=subprocess.run([probe,'edition',m],capture_output=True,text=True);assert p.returncode==rc;return p.stdout
    def seal(r):return card.body({'edition':r,'sha256':hashlib.sha256(card.body(r)).hexdigest()})+b'\n'
    good=seal(record);assert edition(good,0).split()==['7',str(len(blob)),r['sha256']]
    for body in [good.replace(b'"generation":7',b'"generation":8'),good+b'!',good[:-3],seal(dict(record,layers={'europe-terrain':{'bytes':1<<31,'sha256':'a'*64}})),seal(dict(record,layers={'other':layer}))]:edition(body,2)
    return len(points)


SITES=[('Ben Nevis',-5.0035,56.7969),('Glenfinnan',-5.439,56.872),('Snowdon',-4.076,53.068),('Slieve Donard',-5.9217,54.18),('Carrauntoohil',-9.742,51.999),('London',-.126,51.531),
       ('Engelberg',8.404,46.821),('Mont Blanc',6.865,45.833),('Genova',8.922,44.416),('Nice',7.261,43.704),('Flåm',7.113,60.864),('Benicàssim',.062,40.058),
       ('Finnish Lapland',24.45,67.8),('Rysy',20.089,49.179),('Athens',23.72,37.984),('Lisbon',-9.123,38.714),('Kyiv',30.49,50.441),('Romania',24.739,45.6),
       ('Polder',5.49,52.48),('North Atlantic',-20.5,45.5)]
VIEWS=[('Glenfinnan',-5.439,56.872,30,68),('Liguria',8.29,44.23,40,52),('Flåm',7.115,60.865,40,16)]


def real(area,probe,tmp,picture=None,rail=None):
    grid=area/'europe.egd';src=area/'z8';r=json.loads((area/'europe-report.json').read_bytes());assert card.digest(grid)==r['sha256']
    step=r['nominal_step_m'];h=oracle(src);points=[];expected=[]
    for name,lon,lat in SITES:
        x=round((lon-LON0)*MX/step);y=round((lat-LAT0)*MY/step);a,i=divmod(x,SIDE//step);b,j=divmod(y,SIDE//step)
        points.append((a,b,i,j));expected.append(h(x*step,y*step))
    results={}
    for (name,*_),e,g in zip(SITES,expected,samples(probe,grid,points)):
        assert (e is None and g is None) or (e is not None and g is not None and abs(e-g)<=2.001),(name,e,g)
        results[name]=g
    assert results['Ben Nevis']>1000 and results['Mont Blanc']>4000 and results['Slieve Donard']>600 and results['Polder']<=0 and abs(results['London'])<100
    views={};stride=548;out=Image.new('1',(stride*(len(VIEWS)-1)+540,1004 if rail else 982),1);font=Font('Spleen24');small=Font('Spleen16')
    for i,(name,lon,lat,scale,angle) in enumerate(VIEWS):
        x=round((lon-LON0)*MX);y=round((lat-LAT0)*MY);key='view'+str(i)
        cmd=[probe,'render',grid,str(x),str(y),str(scale),str(angle),tmp,key]
        meta=json.loads(subprocess.check_output(cmd+([rail] if rail else [])));views[name]=meta
        assert meta['tiles']>=4 and meta['contour_segments']>=200 and 3000<meta['black_pixels']<190000 and meta['read_bytes']<400000,meta
        with Image.open(tmp/(key+'.pbm')) as img:out.paste(img.crop((0,0,540,920)),(stride*i,34))
        font.draw(out,(stride*i+5,4),name);small.draw(out,(stride*i+5,957),'Mapterhorn and its data providers · 200 m contours')
        if rail:
            small.draw(out,(stride*i+5,978),'Rail © OpenStreetMap contributors · ODbL 1.0')
            assert meta['track_records']>0 and 1<meta['track_pages']<750,meta
            painted=(tmp/(key+'.pbm')).read_bytes();subprocess.run(cmd,check=True,stdout=subprocess.PIPE);relief=(tmp/(key+'.pbm')).read_bytes();assert painted!=relief
            for at in (0,1,meta['track_pages']//2,meta['track_pages']-1):
                failed=json.loads(subprocess.check_output(cmd+[rail,str(at)]));assert failed['track_records']==0 and (tmp/(key+'.pbm')).read_bytes()==relief
    if picture:out.save(picture,optimize=True)
    if rail:
        # A dense terminal and an entire country exercise both geometry and occupancy-mask painting.
        for name,lon,lat,scale in [('Euston',-.134,51.528,2.2),('Britain overview',-2.9,54.1,850)]:
            args=[probe,'track',grid,str(round((lon-LON0)*MX)),str(round((lat-LAT0)*MY)),str(scale),'0',tmp,'tracks',rail]
            m=json.loads(subprocess.check_output(args));assert m['track_records']>0 and m['black_pixels']>100,m
            assert (m['track_level']==-1)==(name=='Euston'),m;views[name]=m
    priority=json.loads(subprocess.check_output([probe,'priority',grid,ROOT/'firmware/atlas_pro/terrain.bin',ROOT/'examples/field-atlas/switzerland/terrain-detail.bin']))
    return dict(sample_grid_elevations_m=results,viewports=views,field_priority=priority)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('probe',type=Path);p.add_argument('--area',type=Path);p.add_argument('--picture',type=Path);p.add_argument('--rail',type=Path);a=p.parse_args()
    with tempfile.TemporaryDirectory() as work:
        tmp=Path(work);sources();detail_windows();res={'fixture_samples':fixture(tmp,a.probe)}
        if a.area:res.update(real(a.area,a.probe,tmp,a.picture,a.rail))
        print(json.dumps(res,indent=2,ensure_ascii=False))
