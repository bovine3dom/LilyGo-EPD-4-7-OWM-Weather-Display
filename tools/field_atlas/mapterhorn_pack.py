#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Convert a verified, local Mapterhorn extract to a seekable field terrain layer. No network access."""
import argparse
import ctypes as C
import ctypes.util
from functools import lru_cache
import hashlib
import io
import json
from multiprocessing import Pool
import os
from pathlib import Path
import struct
import tempfile
import zlib
import numpy as np
from PIL import Image
from mapterhorn_grid import chart, LAT0,LON0,MX,MY,SIDE

PAGE,PER,VOID=512,41,-32768
HEAD=struct.Struct('<4sHHhhHHBBHIII32s');ENTRY=struct.Struct('<IIHh')
state={}


def heights(rgb):
    # Terrarium: R*256 + G + B/256 - 32768 metres. Keep fractional metres through interpolation.
    a=np.asarray(rgb,dtype=np.int32);v=(a[:,:,0]*65536+a[:,:,1]*256+a[:,:,2]-(32768<<8)).astype('float32')/256
    v[(a[:,:,3]==0)|(v<-12000)|(v>9600)]=np.nan;return v


@lru_cache(maxsize=20)
def raster(x,y):
    src=state['manifest']['tiles'];key=f'{x},{y}'
    if key not in src:raise ValueError('Extract lacks the sampling halo: '+key)
    d=src[key]
    if d is None:return np.full((512,512),np.nan,dtype='float32')
    if not isinstance(d,str) or len(d)!=64 or any(c not in 'abcdef0123456789' for c in d):raise ValueError('Tile hash')
    buf=(state['directory']/'tiles'/(d+'.webp')).read_bytes()
    if hashlib.sha256(buf).hexdigest()!=d:raise ValueError('Source tile checksum: '+key)
    with Image.open(io.BytesIO(buf)) as image:
        if image.format!='WEBP' or image.size!=(512,512):raise ValueError('Expected a 512-pixel Mapterhorn WebP')
        return heights(image.convert('RGBA'))


def sample(u,v,quantise=True):
    # u and v are continuous pixel indices relative to pixel centres. Fetch a small rectangular mosaic per strip.
    ix=np.floor(u).astype('int64');iy=np.floor(v).astype('int64');x=ix.min()//512;y=iy.min()//512
    xx=(ix.max()+1)//512;yy=(iy.max()+1)//512
    mosaic=np.block([[raster(i,j) for i in range(x,xx+1)] for j in range(y,yy+1)])
    fx=(u-ix)[None,:];fy=(v-iy)[:,None];ix=ix[None,:]-512*x;iy=iy[:,None]-512*y
    value=np.zeros((len(v),len(u)),dtype='float64');good=np.ones(value.shape,dtype=bool)
    for i,wx in enumerate((1-fx,fx)):
        for j,wy in enumerate((1-fy,fy)):
            h=mosaic[iy+j,ix+i];weight=wx*wy;good &= np.isfinite(h)|(weight<1e-12);value+=np.nan_to_num(h)*weight
    if not quantise:return np.where(good,value,np.nan).astype('<f4')
    return np.where(good,np.floor(value/4+.5),VOID).astype('<i2')


def encode(a):
    flat=a[0,0]
    if (a==flat).all():return int(flat),b''
    # Take signed 16-bit row differences modulo 65536. A nodata transition must also round trip.
    d=a.copy();d[:,1:]=a[:,1:]-a[:,:-1];d=d.astype('int32');z=(d*2)^(d>>31)
    raw=(z&255).astype('u1').tobytes()+(z>>8).astype('u1').tobytes();lib,ctx,out=state['codec'];k=lib.libdeflate_zlib_compress(ctx,raw,len(raw),out,len(out))
    if not k or zlib.decompress(out.raw[:k])!=raw:raise ValueError('Terrain encoding round trip')
    return 0,out.raw[:k]


def init(directory,n):
    raster.cache_clear();src=(directory/'source.json').read_bytes();manifest=json.loads(src);d=directory/'attribution.json'
    if hashlib.sha256(d.read_bytes()).hexdigest()!=manifest['identity']['credits_sha256']:raise ValueError('Source credit checksum')
    lib=C.CDLL(ctypes.util.find_library('deflate') or 'libdeflate.so');lib.libdeflate_alloc_compressor.argtypes=[C.c_int];lib.libdeflate_alloc_compressor.restype=C.c_void_p
    lib.libdeflate_zlib_compress.argtypes=[C.c_void_p,C.c_void_p,C.c_size_t,C.c_void_p,C.c_size_t];lib.libdeflate_zlib_compress.restype=C.c_size_t
    ctx=lib.libdeflate_alloc_compressor(12)
    if not ctx:raise MemoryError('Host encoder')
    state.update(directory=directory,manifest=manifest,n=n,codec=(lib,ctx,C.create_string_buffer(40000)),source=hashlib.sha256(src).digest())


def strip(job):
    x,y,width=job;n=state['n'];step=SIDE//n;world=512*(1<<state['manifest']['identity']['zoom'])
    X=x*SIDE+step*np.arange(n*width+1);Y=y*SIDE+step*np.arange(n+1)
    u=((LON0+X/MX+180)/360)*world-.5;v=((1-np.arcsinh(np.tan(np.radians(LAT0+Y/MY)))/np.pi)*.5)*world-.5
    a=sample(u,v);return [encode(a[:,i*n:(i+1)*n+1]) for i in range(width)]


def pack(directory,target,cells,workers,bounds=None):
    if cells not in (16,32,64,128) or not 1<=workers<=32:raise ValueError('Invalid grid or worker count')
    manifest=json.loads((directory/'source.json').read_bytes());source=hashlib.sha256((directory/'source.json').read_bytes()).digest();ident=manifest['identity'];bounds=bounds or ident['bbox']
    x,y,xx,yy=chart(bounds);sx,sy,ex,ey=chart(ident['bbox']);nx,ny=xx-x,yy-y
    if not (sx<=x<xx<=ex and sy<=y<yy<=ey and nx*ny<=1000000):raise ValueError('Select a subset of the local extract')
    num=nx*ny;pages=(num+PER-1)//PER;base=(pages+1)*PAGE;directory_rows=bytearray(pages*PAGE);pos=base;counts=[0,0,0];i=0
    target.parent.mkdir(parents=True,exist_ok=True)
    jobs=((a,b,min(xx-a,16)) for b in range(y,yy) for a in range(x,xx,16))
    fd,tmp=tempfile.mkstemp(dir=target.parent,prefix='.'+target.name+'.');os.close(fd);tmp=Path(tmp)
    try:
        with tmp.open('w+b') as out, Pool(workers,initializer=init,initargs=(directory,cells)) as pool:
            out.seek(base)
            for block in pool.imap(strip,jobs,chunksize=4):
                for constant,b in block:
                    if len(b)>40000 or pos+len(b)>1<<30:raise ValueError('Split this layer into smaller regions')
                    off=0
                    if b:off=pos;out.write(b);pos+=len(b)
                    counts[0 if b else 2 if constant==VOID else 1]+=1
                    ENTRY.pack_into(directory_rows,(i//PER)*PAGE+12+(i%PER)*12,off,zlib.crc32(b),len(b),constant);i+=1
            if i!=num:raise ValueError('Incomplete terrain')
            header=bytearray(PAGE);HEAD.pack_into(header,0,b'EGD1',1,SIDE,x,y,nx,ny,cells,ident['zoom'],0,pos,base,0x43484731,source)
            crc=zlib.crc32(header[:-4]);struct.pack_into('<I',header,508,crc);out.seek(0);out.write(header)
            v=memoryview(directory_rows)
            for p in range(pages):
                page=v[p*PAGE:(p+1)*PAGE];struct.pack_into('<4sII',page,0,b'EGI1',p,crc);struct.pack_into('<I',page,508,zlib.crc32(page[:508]));out.write(page)
            out.flush();os.fsync(out.fileno())
        if tmp.stat().st_size!=pos:raise ValueError('Length mismatch')
        with tmp.open('rb') as f:digest=hashlib.file_digest(f,'sha256').hexdigest()
        tmp.replace(target)
    finally:tmp.unlink(missing_ok=True)
    return dict(format='EGD1',bbox=bounds,grid_tiles=[x,y,nx,ny],tile_count=num,encoded=counts[0],constant=counts[1],all_void=counts[2],nominal_step_m=SIDE//cells,
                bytes=pos,sha256=digest,source_manifest_sha256=source.hex(),source=ident)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('source',type=Path);p.add_argument('output',type=Path);p.add_argument('--cells',type=int,default=64)
    p.add_argument('--workers',type=int,default=1);p.add_argument('--bbox',nargs=4,type=float)
    a=p.parse_args();print(json.dumps(pack(a.source,a.output,a.cells,a.workers,a.bbox),indent=2))
