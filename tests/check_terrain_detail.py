#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the complete regional paint build with local Terrarium data and an independent scalar sampler."""
import hashlib
import io
import json
import math
from pathlib import Path
import struct
import tempfile
import zlib
import numpy as np
from PIL import Image
from check_europe_terrain import make_source, oracle, pack, card, LAT0, MY, SIDE
from terrain_detail_plan import box
from detail_paint import products, curves, LINE
from detail_stage import check, ORDER, SPEC, ENTRY


def source(src):
    make_source(src)
    m=json.loads((src/'source.json').read_bytes())
    for key,old in m['tiles'].items():
        if old is None:continue
        x,y=map(int,key.split(','));yy,xx=np.mgrid[:512,:512];a=512*x+xx;b=512*y+yy
        h=1300+550*np.sin(2*np.pi*a/55)+350*np.cos(2*np.pi*b/37)+250*np.sin(2*np.pi*(a+b)/15)
        z=(32768<<8)+np.rint(np.where(a>(8.64+180)/360*(512<<8),h,0)*256).astype('i4')
        rgba=np.empty((512,512,4),dtype='u1');rgba[:,:,0]=z>>16;rgba[:,:,1]=z>>8;rgba[:,:,2]=z;rgba[:,:,3]=np.where((a%49<5)&(b%43<7),0,255)
        buf=io.BytesIO();Image.fromarray(rgba).save(buf,'WEBP',lossless=True,exact=True);data=buf.getvalue();d=hashlib.sha256(data).hexdigest()
        (src/'tiles'/(d+'.webp')).write_bytes(data);m['tiles'][key]=d
    (src/'source.json').write_text(json.dumps(m));return card.digest(src/'source.json')


def entry(buf,x,y):
    x0,y0,nx,ny=struct.unpack_from('<hhHH',buf,8);assert x0<=x<x0+nx and y0<=y<y0+ny
    i=(y-y0)*nx+x-x0;off,_,n,v=ENTRY.unpack_from(buf,512*(1+i//41)+12+(i%41)*12)
    return buf[off:off+n],v


def tone(block,i,j):
    b,kind=block
    if not b:return None if kind==-32768 else kind
    if not kind&2:b=zlib.decompress(b)
    assert len(b)==4096+2048*(kind&1)
    p=(127-j)*128+i
    if kind&1 and not (b[4096+p//8] & (128>>(p%8))):return None
    return b[p//4]>>(6-2*(p%4))&3


def scalar(height,x,y):
    def smooth(a,b):
        v=[height(a,b),height(a-32,b),height(a+32,b),height(a,b-32),height(a,b+32)]
        return None if None in v else (4*v[0]+sum(v[1:]))/8
    w,e,s,n=[smooth(x+a,y+b) for a,b in [(-32,0),(32,0),(0,-32),(0,32)]]
    if None in (w,e,s,n):return None
    east=(e-w)/64*math.cos(math.radians(LAT0))/math.cos(math.radians(LAT0+y/MY));south=(s-n)/64
    slope=east**2+south**2;light=(.7071+.5*east+.5*south)/math.sqrt(1+slope)
    return max(sum(light<t for t in (.64,.48,.25)),int(slope>.32**2))


def unpack(block):
    data,v=block
    if not data:return []
    n,=struct.unpack_from('<H',data);raw=data[2:] if v&2 else zlib.decompress(data[2:]);assert len(raw)==n and raw[:4]==b'CVP1'
    count,=struct.unpack_from('<H',raw,4);pos=6;paths=[]
    for _ in range(count):
        h,n,x0,y0,x1,y1=LINE.unpack_from(raw,pos);pos+=LINE.size;xy=np.frombuffer(raw,'<u2',2*n,offset=pos).reshape(n,2);pos+=4*n
        assert h%200==0 and n>=2 and max(x1,y1)<=SIDE//4 and [x0,y0,x1,y1]==[*xy.min(axis=0),*xy.max(axis=0)]
        paths.append((h,xy))
    assert pos==len(raw);return paths


def test(root):
    src=root/'source';ident=source(src);rect=(-4,-3,1,1);bbox=box(rect);s=bytes.fromhex(ident)
    files={'height.egd':pack.pack(src,root/'height.egd',128,1,bbox)};files.update(products(src,root,bbox,1,ident))
    for name,spec in zip(ORDER,SPEC):
        assert check(root/name,spec,rect,s,8)=={k:files[name][k] for k in ('sha256','bytes')}
    b=(root/'shade.esd').read_bytes();h=oracle(src);seen=set();count=0
    for y in range(3*rect[1],3*rect[3]):
        for x in range(3*rect[0],3*rect[2]):
            block=entry(b,x,y)
            for i,j in [(0,0),(127,127),(0,72),(127,79),(4,127),(37,42),(99,64)]:
                got=tone(block,i,j);want=scalar(h,(x*128+i+.5)*32,(y*128+j+.5)*32)
                assert got==want,(x,y,i,j,got,want);seen.add(got);count+=1
    assert seen=={0,1,2,3,None},seen
    for name in ('contour12.ecd','contour48.ecd'):
        v=(root/name).read_bytes();assert sum(len(unpack(entry(v,x,y))) for y in range(rect[1],rect[3]) for x in range(rect[0],rect[2]))>10
    yy,xx=np.mgrid[:129,:129];lower=curves(100+xx+yy);upper=curves(228+xx+yy)
    for a,b2 in zip(lower,upper):
        def edge(paths,y):return {(z,int(x)) for z,line in unpack(paths) for x,t in line if t==y and 0<x<SIDE//4}
        assert edge(a,SIDE//4) and edge(a,SIDE//4)==edge(b2,0)
    assert curves(-32768)==[(b'',-32768)]*2 and curves(0)==[(b'',0)]*2
    for pos in (4,512+13,len(b)-1):
        damaged=bytearray(b);damaged[pos]^=16;bad=root/'bad.esd';bad.write_bytes(damaged)
        try:check(bad,SPEC[1],rect,s,8)
        except ValueError:pass
        else:raise AssertionError(pos)
    return {'shade_samples':count,'contour_seams':2,'damaged_files_rejected':3}

if __name__=='__main__':
    with tempfile.TemporaryDirectory() as t:print(json.dumps(test(Path(t))))
