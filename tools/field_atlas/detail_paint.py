# SPDX-License-Identifier: GPL-3.0-only
"""Build paged slope tones and two contour levels from local, verified elevation data."""
from contextlib import ExitStack
from functools import lru_cache
import hashlib
import mmap
from multiprocessing import Pool
import os
from pathlib import Path
import struct
import tempfile
import zlib
import contourpy
import numpy as np
import shapely
import mapterhorn_pack as dem
from mapterhorn_grid import chart, SIDE, MX, MY, LON0, LAT0
from mapterhorn_pack import PAGE, PER, VOID, HEAD, ENTRY

CONFIG={'shade.esd':(b'ESD1',b'ESI1',4096,128,0),
        'contour12.ecd':(b'ECD1',b'ECI1',SIDE,128,12),'contour48.ecd':(b'ECD1',b'ECI1',SIDE,128,48)}
LINE=struct.Struct('<hHHHHH');G={}

def sha(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


class Pages:
    def __init__(self,path,source,chartbox,zoom):
        self.path=path;self.source=source;self.zoom=zoom;self.magic,self.leaf,self.side,self.cells,self.tol=CONFIG[path.name]
        k=SIDE//self.side;x,y,e,n=chartbox;self.x,self.y=x*k,y*k;self.nx,self.ny=(e-x)*k,(n-y)*k;self.num=self.nx*self.ny
        self.pages=(self.num+PER-1)//PER;self.base=PAGE*(self.pages+1);self.end=self.base
        self.index=bytearray(PAGE*self.pages);self.seen=bytearray(self.num);self.counts=[0,0,0,0]
    def __enter__(self):
        self.f=tempfile.NamedTemporaryFile(dir=self.path.parent,prefix='.'+self.path.name,suffix='.part',delete=False);self.f.seek(self.base);return self
    def __exit__(self,*exc):
        self.f.close();Path(self.f.name).unlink(missing_ok=True)
    def add(self,x,y,row):
        data,kind=row;key=(y-self.y)*self.nx+x-self.x
        if not (self.x<=x<self.x+self.nx and self.y<=y<self.y+self.ny) or self.seen[key]:raise ValueError('Duplicate or outside tile')
        self.seen[key]=1;size=len(data);off=0
        if size:
            if size>65535 or self.end+size>1<<30:raise ValueError('Region size limit')
            off=self.end;self.f.write(data);self.end+=size
        ENTRY.pack_into(self.index,key//PER*PAGE+12+(key%PER)*ENTRY.size,off,zlib.crc32(data),size,kind)
        self.counts[0 if size else 1 if kind>=0 else 2 if kind==VOID else 3]+=1
    def finish(self):
        if not all(self.seen):raise ValueError('Incomplete directory')
        h=bytearray(PAGE);HEAD.pack_into(h,0,self.magic,1,self.side,self.x,self.y,self.nx,self.ny,self.cells,self.zoom,self.tol,self.end,self.base,0x43484731,self.source)
        tag=zlib.crc32(h[:508]);struct.pack_into('<I',h,508,tag);self.f.seek(0);self.f.write(h);v=memoryview(self.index)
        for p in range(self.pages):
            b=v[p*PAGE:(p+1)*PAGE];struct.pack_into('<4sII',b,0,self.leaf,p,tag);struct.pack_into('<I',b,508,zlib.crc32(b[:508]));self.f.write(b)
        self.f.flush();os.fsync(self.f.fileno());tmp=Path(self.f.name)
        if self.end!=tmp.stat().st_size:raise ValueError('Region length')
        digest=sha(tmp);tmp.replace(self.path)
        return dict(bytes=self.end,sha256=digest,grid=[self.x,self.y,self.nx,self.ny],format=self.magic.decode(),tolerance_m=self.tol,
                    encoded=self.counts[0],constant_or_empty=self.counts[1],void=self.counts[2],fallback=self.counts[3])


def init(src,grid,source):
    dem.init(src,128);uniform.cache_clear();f=grid.open('rb');mm=mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ);f.close()
    h=mm[:512];m,ver,side,x,y,nx,ny,cells,zoom,flags,size,base,proj,ident=HEAD.unpack_from(h)
    tag=zlib.crc32(h[:508]);npages=(nx*ny+PER-1)//PER
    if (m,ver,side,cells,flags,size,base,proj,ident)!=(b'EGD1',1,SIDE,128,0,len(mm),(npages+1)*PAGE,0x43484731,source) or tag!=int.from_bytes(h[508:],'little'):raise ValueError('Height header')
    for p in range(npages):
        b=mm[(p+1)*PAGE:(p+2)*PAGE]
        if struct.unpack_from('<4sII',b)!=(b'EGI1',p,tag) or zlib.crc32(b[:508])!=int.from_bytes(b[508:],'little'):raise ValueError('Height directory')
    G.update(mm=mm,x=x,y=y,nx=nx,ny=ny,world=512*(1<<zoom),base=base)


def elevations(x,y):
    key=(y-G['y'])*G['nx']+x-G['x'];mm=G['mm'];off,crc,size,v=ENTRY.unpack_from(mm,(1+key//PER)*PAGE+12+key%PER*ENTRY.size)
    if not size:
        if off or crc or (v!=VOID and not -3000<=v<=2400):raise ValueError('Constant height')
        return v
    buf=mm[off:off+size]
    if v or off<G['base'] or len(buf)!=size or zlib.crc32(buf)!=crc:raise ValueError('Height payload')
    raw=np.frombuffer(zlib.decompress(buf),dtype='u1').reshape(2,129,129);zz=raw[0].astype('i4')+256*raw[1].astype('i4')
    return np.cumsum((zz>>1)^-(zz&1),axis=1,dtype='i4').astype('<i2')


@lru_cache(maxsize=128)
def uniform(x,y):
    a=dem.raster(x,y);v=a[0,0]
    if np.isfinite(v):return float(v) if np.all(a==v) else None
    return VOID if np.isnan(a).all() else None


def compact(raw,kind=0,prefix=False):
    buf=zlib.compress(raw,3)
    if len(buf)+16>=len(raw):buf=raw;kind|=2
    elif zlib.decompress(buf)!=raw:raise ValueError('Paint encoding round trip')
    return ((struct.pack('<H',len(raw)) if prefix else b'')+buf,kind)


def shade_block(h,east_scale):
    # h has a two-sample halo. North increases with the row number in the chart; the reference light is northwest.
    smooth=(4*h[1:-1,1:-1]+h[:-2,1:-1]+h[2:,1:-1]+h[1:-1,:-2]+h[1:-1,2:])*.125
    e=(smooth[1:-1,2:]-smooth[1:-1,:-2])*east_scale/64;s=(smooth[:-2,1:-1]-smooth[2:,1:-1])/64
    slope=e*e+s*s;light=(.7071+.5*e+.5*s)/np.sqrt(1+slope)
    tone=(light<.64).astype('u1')+(light<.48)+(light<.25);tone=np.maximum(tone,slope>.32**2);good=np.isfinite(light)
    return tone,good


def shade(x,y):
    # One 12,288 m work tile gives nine 4,096 m card blocks.
    coord=(np.arange(-2,386)+.5)*32;world=G['world'];lon=LON0+(x*SIDE+coord)/MX;lat=LAT0+(y*SIDE+coord)/MY
    u=(lon+180)/360*world-.5;v=(1-np.arcsinh(np.tan(np.radians(lat)))/np.pi)*(.5*world)-.5
    first=True;uniform_all=True
    for j in range(int(np.floor(v.min()))//512,(int(np.floor(v.max()))+1)//512+1):
        for i in range(int(np.floor(u.min()))//512,(int(np.floor(u.max()))+1)//512+1):
            a=uniform(i,j)
            if a is None or (not first and a!=old):uniform_all=False;break
            old=a;first=False
        if not uniform_all:break
    if uniform_all:return [(b'',VOID if old==VOID else 0)]*9
    h=dem.sample(u,v,quantise=False);tone,good=shade_block(h,(np.cos(np.radians(LAT0))/np.cos(np.radians(lat[2:-2])))[:,None]);out=[]
    for j in range(3):
        for i in range(3):
            t=tone[j*128:(j+1)*128,i*128:(i+1)*128][::-1];g=good[j*128:(j+1)*128,i*128:(i+1)*128][::-1]
            if not g.any():out.append((b'',VOID));continue
            full=g.all()
            if full and (t==t[0,0]).all():out.append((b'',int(t[0,0])));continue
            raw=((t[:,::4]<<6)|(t[:,1::4]<<4)|(t[:,2::4]<<2)|t[:,3::4]).tobytes()
            out.append(compact(raw if full else raw+np.packbits(g,axis=1).tobytes(),int(not full)))
    return out


def curves(h):
    if isinstance(h,int):return [(b'',VOID if h==VOID else 0)]*2
    valid=h!=VOID
    if not valid.any():return [(b'',VOID)]*2
    a=h.astype('f8')*4;a[~valid]=np.nan;lo=np.nanmin(a);hi=np.nanmax(a);first=(int(lo)//200+1)*200
    if first>hi:return [(b'',0)]*2
    axis=np.arange(129)*96;cg=contourpy.contour_generator(x=axis,y=axis,z=a,name='serial',line_type='Separate',corner_mask=False)
    lines=[];levels=[]
    for level in range(first,int(hi)+1,200):
        for path in cg.lines(level-1e-6):
            if len(path)>1:lines.append(path);levels.append(level)
    if not lines:return [(b'',0)]*2
    geom=shapely.linestrings(np.concatenate(lines),indices=np.repeat(np.arange(len(lines)),[len(q) for q in lines]));out=[]
    for tol in (12,48):
        simple=shapely.simplify(geom,tol,preserve_topology=False);xy,ix=shapely.get_coordinates(simple,return_index=True)
        q=np.rint(xy*.25).astype('<u2');edges=np.flatnonzero(np.r_[True,ix[1:]!=ix[:-1],True]);paths=[];total=6
        for i,j in zip(edges,edges[1:]):
            if j-i<2:continue
            pts=q[i:j];keep=np.r_[True,np.any(pts[1:]!=pts[:-1],axis=1)];pts=pts[keep]
            if len(pts)<2 or (len(pts)<4 and np.array_equal(pts[0],pts[-1])):continue
            if pts.max()>SIDE//4:raise ValueError('Contour coordinate')
            total+=LINE.size+4*len(pts)
            if total>60000:break
            paths.append(LINE.pack(levels[ix[i]],len(pts),*pts.min(axis=0),*pts.max(axis=0))+pts.tobytes())
        if total>60000:out.append((b'',-1));continue  # The device can march this dense tile from its checked height grid.
        out.append(compact(b'CVP1'+struct.pack('<H',len(paths))+b''.join(paths),prefix=True) if paths else (b'',0))
    return out


def tile(args):
    x,y=args;return x,y,shade(x,y),curves(elevations(x,y))


def products(src,r,bbox,workers,checksum):
    box=chart(bbox);x,y,e,n=box;source=bytes.fromhex(checksum)
    import json
    zoom=json.loads((src/'source.json').read_bytes())['identity']['zoom']
    with ExitStack() as stack:
        files=[stack.enter_context(Pages(r/name,source,box,zoom)) for name in CONFIG];s,near,far=files
        with Pool(workers,initializer=init,initargs=(src,r/'height.egd',source)) as pool:
            for i,j,blocks,lines in pool.imap(tile,((i,j) for j in range(y,n) for i in range(x,e)),chunksize=4):
                for k,entry in enumerate(blocks):s.add(i*3+k%3,j*3+k//3,entry)
                near.add(i,j,lines[0]);far.add(i,j,lines[1])
        return {f.path.name:f.finish() for f in files}
