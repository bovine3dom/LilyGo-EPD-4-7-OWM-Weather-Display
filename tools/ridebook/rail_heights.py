#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Match 3D Swiss railway axes to exact field paths. Keep gaps at ambiguous tracks and levels."""
import argparse
from bisect import bisect_right
from collections import defaultdict
from hashlib import sha256
from itertools import groupby
from math import ceil, floor, hypot
from pathlib import Path
import json
import struct
import zlib
from rasterio.warp import transform
from field_alignment import DIR,PT,RailPath,lonlat
from tunnel_windows import edge_key,structures,TUNNEL,SURFACE

STEP=128; GRID=128; REACH=18; TOL=3

def summit_height(fraction):
    # Engineering profile: Göschenen north portal, summit 7,822 m in, grade change, Airolo south portal.
    # Use relative portal distance so the 4 m OSM grid and the measured tunnel can have different lengths.
    knots=[(0.,1106.89),(7822/15003,1151.42),((7822+2273)/15003,1150.1),(1.,1141.74)]
    for (a,h),(b,z) in zip(knots,knots[1:]):
        if a<=fraction<=b:return h+(z-h)*(fraction-a)/(b-a)
    raise ValueError('Outside summit tunnel')

def samples(book,graph,lines):
    z=zlib.decompress(book.read_bytes()[8:]);magic,n,width=struct.unpack_from('<4sHH',z)
    if magic!=b'JNY1' or width!=DIR.size:raise ValueError('Field book')
    levels=structures(graph);targets=[];plans=[]
    for i in range(n):
        title,*_,off,np,_,_,_=DIR.unpack_from(z,8+i*width);name=title.partition(b'\0')[0].decode('latin1')
        group=[];plans.append((name,group))
        if lines and name not in lines:continue
        path=RailPath(name,list(PT.iter_unpack(z[off:off+np*12])))
        points=[lonlat(*p) for p in path.xy];X,Y=transform('EPSG:4326','EPSG:2056',*[tuple(v) for v in zip(*points)])
        kinds=[levels.get(edge_key(*path.xy[j:j+2])) for j in range(len(X)-1)];long={}
        for state,rows in groupby(range(len(kinds)),key=kinds.__getitem__):
            if state!=TUNNEL:continue
            rows=list(rows);a,b=rows[0],rows[-1]+1;length=path.d[b]-path.d[a]
            if length<=1000:continue
            # Check both physical portals, direction, length and the mountain line. The base bore stays separate.
            u,v=points[a],points[b];verified=(name=='Gotthard mountain' and 14900<length<15170 and
                hypot(u[0]-8.58856,u[1]-46.66282)<.001 and hypot(v[0]-8.60349,v[1]-46.52832)<.001)
            for k in rows:long[k]=(path.d[a],length,verified)
        for m in range(0,int(path.d[-1])+1,STEP):
            j=min(len(X)-2,bisect_right(path.d,m)-1);u=(m-path.d[j])/(path.d[j+1]-path.d[j]);dx=X[j+1]-X[j];dy=Y[j+1]-Y[j];ds=hypot(dx,dy)
            if ds==0:group.append(None);continue
            v=[X[j]+u*dx,Y[j]+u*dy,dx/ds,dy/ds,kinds[j],float('inf'),0.,-float('inf'),float('inf')]
            group.append(v)
            if j in long:
                start,length,verified=long[j]
                if verified:
                    h=summit_height((m-start)/length);v[5:]=[0.,h,h,h]
                continue  # Long bores need a checked vertical profile. A portal-to-portal chord can miss the summit.
            if v[4] in (TUNNEL,SURFACE):targets.append(v)
    if lines and set(lines)-{name for name,_ in plans}:raise ValueError('Unknown field section')
    return targets,plans

def axes(shp,dbf):
    # PolyLineZ, EPSG:2056 horizontal, LN02 metres vertical. SHP and dBASE use the same record order.
    with shp.open('rb') as f, dbf.open('rb') as d:
        h=f.read(100);head=d.read(32);nr,hlen,rlen=struct.unpack_from('<IHH',head,4)
        if struct.unpack_from('>I',h)[0]!=9994 or struct.unpack_from('<I',h,32)[0]!=13:raise ValueError('Expected PolyLineZ')
        fields={};off=1;hdr=d.read(hlen-32)
        for i in range(0,len(hdr)-31,32):
            name=hdr[i:i+11].partition(b'\0')[0].decode();n=hdr[i+16];fields[name]=slice(off,off+n);off+=n
        for i in range(nr):
            ix,words=struct.unpack('>II',f.read(8));r=f.read(words*2);row=d.read(rlen)
            if ix!=i+1 or len(r)!=words*2 or len(row)!=rlen:raise ValueError('Railway record order')
            if row[:1]==b'*' or r[:4]==b'\0'*4:continue
            typ,*_,parts,np=struct.unpack_from('<I4dII',r)
            if typ!=13 or parts<1 or np<2:raise ValueError('Rail axis record')
            k=44+parts*4;p=list(struct.iter_unpack('<dd',r[k:k+16*np]));z=struct.unpack_from('<'+'d'*np,r,k+16*np+16)
            breaks=(*struct.unpack_from('<'+'I'*parts,r,44),np);kind=row[fields['KUNSTBAUTE']].strip()
            if kind not in (b'Tunnel',b'Unterfuehrung',b'Galerie',b'Bruecke',b'Gedeckte Bruecke',b'Keine',b'in/auf Gebaeude'):continue
            for a,b in zip(breaks,breaks[1:]):yield kind,zip(p[a:b],z[a:b])

def match(targets,ways):
    grid=defaultdict(list)
    for p in targets:grid[floor(p[0]/GRID),floor(p[1]/GRID)].append(p)
    for kind,coords in ways:
        prev=None;covered=kind in (b'Tunnel',b'Unterfuehrung',b'Galerie')
        for (x,y),z in coords:
            if prev is None:prev=(x,y,z);continue
            a,b,c=prev;prev=(x,y,z);dx=x-a;dy=y-b;ds=hypot(dx,dy)
            if ds<.01 or not 0<c<4000 or not 0<z<4000 or abs(z-c)>.5*ds+2:continue
            nx,ny=dx/ds,dy/ds;steps=ceil(ds/(2*GRID));tested=set()
            for k in range(steps):
                lo=k/steps;hi=(k+1)/steps;px=a+lo*dx;qx=a+hi*dx;py=b+lo*dy;qy=b+hi*dy
                for xx in range(floor((min(px,qx)-REACH)/GRID),floor((max(px,qx)+REACH)/GRID)+1):
                    for yy in range(floor((min(py,qy)-REACH)/GRID),floor((max(py,qy)+REACH)/GRID)+1):
                        key=xx,yy
                        if key in tested:continue
                        tested.add(key)
                        for p in grid.get(key,()):
                            if (p[4]==TUNNEL)!=covered or abs(nx*p[2]+ny*p[3])<.9:continue
                            t=min(ds,max(0.,(p[0]-a)*nx+(p[1]-b)*ny));err=(p[0]-a-t*nx)**2+(p[1]-b-t*ny)**2
                            if err>REACH**2:continue
                            h=c+(z-c)*(t/ds);p[7]=max(p[7],h);p[8]=min(p[8],h)
                            if err<p[5]:p[5]=err;p[6]=h

def simplify(vals):
    first,last=0,len(vals)-1;keep={first,last};todo=[(first,last)]
    while todo:
        a,b=todo.pop()
        if b<=a+1:continue
        err,k=max((abs(vals[i]-vals[a]-(vals[b]-vals[a])*(i-a)/(b-a)),i) for i in range(a+1,b))
        if err>TOL:keep.add(k);todo.extend(((a,k),(k,b)))
    return sorted(keep)

def build(book,graph,shp,dbf,out,lines):
    if (sha256(shp.read_bytes()).hexdigest(),sha256(dbf.read_bytes()).hexdigest())!=(
        '512a3d3300337e34f28be40e06ce0f049e32d31709c8de56e458dd48eb0eec07','8961ca8542ff99bafa57024ab265ae00c68c16bf7fe8d6fc674c7a1e5c04bf17'):
        raise ValueError('Supply the matching swissTLM3D 2026-02 railway SHP and DBF in LV95 / LN02')
    pts,plans=samples(book,graph,lines);match(pts,axes(shp,dbf));knots=[];starts=[];stats={}
    for name,group in plans:
        starts.append(len(knots));seq=[];valid=0
        for j,p in enumerate([*group,None]):
            if p is not None and p[5]<=REACH**2 and p[7]-p[8]<=8:seq.append(round(p[6]));continue
            if len(seq)>=2:
                valid+=len(seq)
                for k in simplify(seq):knots.append(((0x8000 if not k else 0)|(j-len(seq)+k),seq[k]))
            seq=[]
        stats[name]=dict(samples=len(group),matched=valid,knots=len(knots)-starts[-1])
    starts.append(len(knots));payload=struct.pack('<IHH',zlib.crc32(book.read_bytes()),len(plans),STEP)+struct.pack('<'+'H'*len(starts),*starts)
    payload+=b''.join(struct.pack('<Hh',*k) for k in knots);out.write_bytes(b'RZ01'+struct.pack('<I',zlib.crc32(payload))+payload)
    print(json.dumps(dict(bytes=8+len(payload),step_m=STEP,lines=stats),ensure_ascii=False,indent=2))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for k in ('book','graph','shp','dbf','out'):p.add_argument(k,type=Path)
    p.add_argument('--line',action='append',default=[]);a=p.parse_args();build(a.book,a.graph,a.shp,a.dbf,a.out,a.line)
