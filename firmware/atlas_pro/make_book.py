# SPDX-License-Identifier: GPL-3.0-only
"""Build the device route data. --reference-pages renders the host-only visual target."""
import itertools
import math
import multiprocessing
import os
from pathlib import Path
import sys
import textwrap
import struct
from datetime import datetime
from zoneinfo import ZoneInfo
import zlib

import numpy as np
from PIL import Image

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1];sys.path.insert(0,str(ROOT/'tools/field_atlas'))
from font import Font
from pack import Atlas,records,write
from render import Renderer,intersects
from simulate import Trip
from scenery import Scenery
from corridor import DEM_CREDIT

W,MH=540,920
EXAMPLE=ROOT/'examples/field-atlas/zurich-chur'
render=None

def fit(trip,s,d,mpp):
    """Select the longest continuous forward path that fits at a fixed scale."""
    offsets=np.arange(-500,3601,50)
    points=np.array([trip.at(np.clip(s+d*t,0,trip.s[-1]))[:2] for t in offsets])
    a=points[10];v=points[18]-points[6]
    if np.linalg.norm(v)<1: v=np.array(trip.at(s)[2:4])*d
    base=math.atan2(v[0],v[1]); winner=None
    for extra in range(-65,66,5):
        angle=math.radians(5*round((math.degrees(base)+extra)/5))
        up=np.array([math.sin(angle),math.cos(angle)]);right=np.array([up[1],-up[0]])
        f=(points-a)@up;r=(points-a)@right
        # The train enters a fresh page near its lower third. Shift sideways at a bend.
        fore=195*mpp;lateral=np.clip((r[8:45].min()+r[8:45].max())*.5,-72*mpp,72*mpp)
        inside=(abs(r-lateral)<(W/2-24)*mpp)&(abs(f-fore)<(MH/2-28)*mpp)
        n=sum(1 for _ in itertools.takewhile(bool,inside[10:]))
        back=sum(1 for _ in itertools.takewhile(bool,inside[9::-1]))
        available=s if d<0 else trip.s[-1]-s
        forward=min(available,max(0,(n-1)*50))
        score=(forward+.18*back*50-.65*abs(extra)-.03*np.mean(abs(r[8:35]-lateral)))
        c=a+fore*up+lateral*right
        if winner is None or score>winner[0]:winner=(score,(round(c[0]),round(c[1]),mpp,*up,s,d))
    return winner[1]

def plans(at,trip):
    pts=np.array(trip.points,dtype=float);up=pts[-1]-pts[0];up/=np.linalg.norm(up)
    right=np.array([up[1],-up[0]]);a,b=pts@right,pts@up
    c=(a.min()+a.max())*.5*right+(b.min()+b.max())*.5*up
    pages=[(round(c[0]),round(c[1]),max(np.ptp(a)/(W-95),np.ptp(b)/(MH-100)),*up,0.,0)]
    stops=[]
    for x,y,k,_,name in at.labels:
        if k:continue
        near=np.flatnonzero((pts[:,0]-x)**2+(pts[:,1]-y)**2<190**2)
        if not len(near): continue
        indices=np.unique(np.clip(np.r_[near,near-1],0,len(trip.edges)-1));s=trip.chainage(x,y,indices)
        if math.dist((x,y),trip.at(s)[:2])<=130:stops.append(s)
    stops=sorted(stops)
    for d in (1,-1):
        for s in np.r_[np.arange(0,trip.s[-1],980),trip.s[-1]]:
            pages.append(fit(trip,float(s),d,3.2))
        prev=-1000
        for s in stops:
            if s-prev>=420:pages.append(fit(trip,float(s),d,1.6));prev=s
        # Centre scenery on the local valley. At 40 m/px each side spans about 11 km.
        for s in np.r_[np.arange(0,trip.s[-1],7000),trip.s[-1]]:
            a=np.array(trip.at(max(0,s-2200))[:2]);b=np.array(trip.at(min(trip.s[-1],s+2200))[:2])
            u=d*(b-a)/np.linalg.norm(b-a);x,y=trip.at(s)[:2]
            pages.append((round(x),round(y),40.,*u,float(s),2*d))
    return pages

def plane(im):return im.transpose(Image.Transpose.ROTATE_90).tobytes('raw','1;I')

def bake(arg):
    i,(x,y,mpp,ux,uy,s,d)=arg
    img,rects=render.page(x,y,mpp,overview=i==0,portrait=True,up=(ux,uy),wide=abs(d)==2)
    assert all(0<=l<r<W and 0<=t<b<=MH-24 for l,t,r,b in rects)
    assert not any(intersects(a,b) for j,a in enumerate(rects) for b in rects[j+1:])
    raw=plane(img);assert len(raw)==64800
    return zlib.compress(raw,8)

def preview(im,path):
    # These exported images can circulate separately from the interactive map.
    canvas=Image.new('1',(540,988),1);canvas.paste(im)
    credit='© OpenStreetMap contributors · GeoNames · Copernicus DEM'
    font=render.small;font.draw(canvas,((540-font.mask(credit).width)//2,966),credit);canvas.save(path)

def source_card(schedule):
    im=Image.new('1',(540,960),1);y=30
    def para(text,large=False):
        nonlocal y
        font=render.large if large else render.small
        for line in textwrap.wrap(text,width=40 if large else 58,break_long_words=False):
            w,h=font.mask(line).size;assert 28+w<=536 and y+h<=944
            font.draw(im,(28,y),line);y+=h+3
        y+=5
    para('Map sources',True);y+=16
    para('Railways, stations and water',True)
    para('© OpenStreetMap contributors. Open Database License 1.0.')
    para('openstreetmap.org/copyright')
    para('Places and summits',True)
    para('GeoNames · CC BY 4.0. Swiss names and spot heights selected and projected.')
    para('geonames.org  ·  creativecommons.org/licenses/by/4.0/')
    para('Relief and contours',True)
    para(DEM_CREDIT)
    para(DEM_CREDIT.replace('WorldDEM-30','WorldDEM-90'))
    para('Stations and timetables',True)
    annual=HERE/'year.bin'
    dates_table=annual.read_bytes() if annual.exists() else schedule
    first,until=struct.unpack_from('<II',dates_table,8);zone=ZoneInfo('Europe/Zurich')
    dates=[datetime.fromtimestamp(t,zone).strftime('%d %b %Y') for t in (first,until-1)]
    para('opentransportdata.swiss. Zürich-Chur: '+' to '.join(dates)+'.')
    if annual.exists():para('Later dates use the usual weekday pattern.')
    if (HERE/'travel.bin').exists():
        para('Field journey, 9-15 Dec 2026: SBB, SNCF Voyageurs, Trenitalia / CCISS. Italian GTFS conversion: Clément Desouche, CC BY 4.0.')
    para('Clock zones: timezone-boundary-builder (OSM, ODbL 1.0); IANA tzdb.')
    if (HERE/'heights.bin').exists():
        para('Rail elevation',True)
        para('Swiss track heights: © swisstopo, swissTLM3D. Gotthard summit profile: Structurae. Selected and simplified.')
    para('Typeface',True)
    para('Spleen by Frederic Cambus · BSD 2-Clause.')
    if not (HERE/'travel.bin').exists():
        y+=18;para('Buttons',True)
        para('Round key: menu / last map. Pinch or drag to explore.')
        para('Tap BOOT to sleep or wake.')
    im.save(EXAMPLE/'map-sources.png')
    return zlib.compress(plane(im),9)

def fonts(parts):
    fs={n:Font('Spleen'+str(n)) for n in (16,24,32)}
    for n,tag in [(16,'FONT'),(24,'F024'),(32,'F032')]:
        glyph=lambda c:np.packbits(np.asarray(fs[n].mask(c))>0).tobytes()
        parts[tag]=b''.join(glyph(chr(c)) for c in range(32,127))
        parts['UX'+str(n)]=b''.join(glyph(c) for c in 'ÄÖÜäöüéè')
    im=Image.new('1',(540,960),1)
    for n,k,y,t in [(24,1,24,'24 px   Murg / Chur'),(32,1,94,'32 px   Murg / Chur'),(24,2,187,'24 px x2'),(32,2,309,'32 px x2'),(24,1,445,'S3: menu')]:
        mask=fs[n].mask(t);mask=mask.resize((mask.width*k,mask.height*k),Image.Resampling.NEAREST)
        im.paste(0,(17,y),mask)
    parts['FREF']=zlib.compress(plane(im),9);im.save(EXAMPLE/'font-probe.png')

def main():
    global render
    at=Atlas(EXAMPLE/'trip.atlas');trip=Trip(at);render=Renderer(at,Scenery(EXAMPLE/'scenery.npz'))
    pages=plans(at,trip);index=[];images=bytearray()
    start=next(trip.chainage(x,y,range(len(trip.edges))) for x,y,k,_,name in at.labels if k==0 and name=='Murg')-600
    sample=min(range(1,len(pages)),key=lambda i:abs(pages[i][5]-start) if pages[i][6]==1 and pages[i][2]>2 else 1e9)
    sx,sy=next((x,y) for n,x,y in at.meta['via'] if n=='Sargans')
    scenery_sample=min((i for i in range(len(pages)) if pages[i][6]==2),key=lambda i:math.dist(pages[i][:2],(sx,sy)))
    with multiprocessing.get_context('fork').Pool(max(1,min(4,int(os.getenv('SOGOTF_THREADS','1'))))) as pool:
        for i,blob in enumerate(pool.imap(bake,enumerate(pages),chunksize=2)):
            index.append((*pages[i],len(images),len(blob)));images.extend(blob)
            if i in (0,sample,scenery_sample):
                raw=zlib.decompress(blob)
                img=Image.frombytes('1',(960,540),raw,'raw','1;I').transpose(Image.Transpose.ROTATE_270)
                preview(img,EXAMPLE/('portrait-overview.png' if i==0 else 'portrait-mountains.png' if i==scenery_sample else 'portrait-walensee.png'))
    parts=assets(at,trip,start);parts.update(PRT2=records('<iiffffiII',index),IMGS=images)
    if (HERE/'travel.bin').is_file():field_pages(parts)
    write(HERE/'book-reference.bin',parts)
    print(len(index),'host reference pages;',len(images),'compressed page bytes')

def assets(at,trip,start):
    parts={k:at.parts[k] for k in ('META','PROJ','VERT','EDGE','BINS','EIDS')}
    parts.update(PATH=records('<fff',((x,y,s) for (x,y),s in zip(trip.points,trip.s))),DEMO=records('<f',[(start,)]),
                 RIDX=records('<II',sorted((edge,i) for i,edge in enumerate(trip.edges))))
    parts['SCHD']=(EXAMPLE/'rides'/'corridor.rdt').read_bytes()
    parts['INFO']=source_card(parts['SCHD']);fonts(parts)
    return parts

def device_book():
    from types import SimpleNamespace
    global render
    render=SimpleNamespace(small=Font('Spleen16'),large=Font('Spleen24'))
    at=Atlas(EXAMPLE/'trip.atlas');trip=Trip(at)
    start=next(trip.chainage(x,y,range(len(trip.edges))) for x,y,k,_,name in at.labels if k==0 and name=='Murg')-600
    write(HERE/'book.bin',assets(at,trip,start))
    print('Route, timetable, fonts and sources:',(HERE/'book.bin').stat().st_size,'bytes')

def field_pages(parts):
    # Keep every cruise and terrain page. Keep one close-up in each 16 km band in each direction.
    fmt=struct.Struct('<iiffffiII');rows=list(fmt.iter_unpack(parts['PRT2']));choice={}
    for i,(_,_,scale,_,_,s,d,_,_) in enumerate(rows):
        if 1<scale<2:
            band=int(s//16000);key=(d,band);choice[key]=min(choice.get(key,(float('inf'),0)),(abs(s-(band+.5)*16000),i))
    close={r[1] for r in choice.values()};images=bytearray();index=bytearray()
    for i,row in enumerate(rows):
        if 1<row[2]<2 and i not in close:continue
        off,n=row[-2:];index.extend(fmt.pack(*row[:-2],len(images),n));images.extend(parts['IMGS'][off:off+n])
    parts.update(PRT2=index,IMGS=images)

def update_sources():
    from types import SimpleNamespace
    from pack import HEADER,DIR
    global render
    render=SimpleNamespace(small=Font('Spleen16'),large=Font('Spleen24'))
    path=HERE/'book.bin'; data=path.read_bytes(); magic,v,n=HEADER.unpack_from(data);assert (magic,v)==(b'FATL',1)
    parts={}
    for i in range(n):
        k,off,length,crc=DIR.unpack_from(data,HEADER.size+DIR.size*i);chunk=data[off:off+length]
        assert len(chunk)==length and zlib.crc32(chunk)==crc;parts[k.decode()]=chunk
    parts['INFO']=source_card(parts['SCHD'])
    write(path,parts)

if __name__=='__main__':
    if sys.argv[1:]==['--sources-only']:update_sources()
    elif sys.argv[1:]==['--reference-pages']:main()
    elif not sys.argv[1:]:device_book()
    else:raise SystemExit('Use --reference-pages, --sources-only, or no arguments.')
