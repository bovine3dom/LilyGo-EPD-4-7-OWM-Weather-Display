#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check the badge's detailed SD reader. Optional real inputs produce one-bit rail views on the host."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib
from PIL import Image
from check_terrain_detail import test, entry, tone, unpack, ORDER, scalar
from check_europe_terrain import oracle, card, LON0, LAT0, MX, MY, SIDE, Font, pack
from terrain_detail_plan import plan,box
from detail_paint import products


def catalogue(root,x,y,e,n,regions,zoom):
    out=bytearray(4096);cols=(e-x+95)//96;rows=(n-y+95)//96;assert len(regions)==cols*rows
    struct.pack_into('<4sHHHHhhHHHHB',out,0,b'ERG1',1,len(regions),12288,96,x,y,e-x,n-y,cols,rows,zoom)
    for i,r in enumerate(regions):
        a=x+i%cols*96;b=y+i//cols*96;k=64+184*i;s=card.digest(r/'source/source.json');struct.pack_into('<hhhh32s',out,k,a,b,min(a+96,e),min(b+96,n),bytes.fromhex(s))
        for j,name in enumerate(ORDER):
            f=r/name;h=card.digest(f);dst=card.object_at(root,h);dst.parent.mkdir(parents=True,exist_ok=True)
            if not dst.exists():dst.symlink_to(f.resolve())
            struct.pack_into('<I32s',out,k+40+36*j,f.stat().st_size,bytes.fromhex(h))
    struct.pack_into('<I',out,4092,zlib.crc32(out[:4092]));c=root/'catalog.erg';c.write_bytes(out);return c


def run(probe,root,c,rows,h=None,rc=0):
    p=subprocess.run([probe,root,c,h or card.digest(c)],text=True,input=''.join(s+'\n' for s in rows),capture_output=True);assert p.returncode==rc,(p.returncode,p.stderr);return p.stdout.splitlines()


def digest(block):
    if not block[0] and block[1]!=0:return '0 0 2166136261'
    h=2166136261;k=0
    for _,q in unpack(block):
        for a,b in zip(q,q[1:]):
            for i in [*a,*b]:h=((h^int(4*int(i)))*16777619)&0xffffffff
            k+=1
    return f'1 {k} {h}'


def fixture(probe,tmp):
    test(tmp);c=catalogue(tmp,-4,-3,1,1,[tmp],8);b=(tmp/'shade.esd').read_bytes();cv=[(tmp/j).read_bytes() for j in ORDER[2:]];height=oracle(tmp/'source');cmd=[];wanted=[]
    def add(s,v):cmd.append(s);wanted.append(str(v))
    for y in range(-3,1):
        for x in range(-4,1):
            for i,j in [(0,0),(128,128),(42,71)]:
                v=height(x*SIDE+i*96,y*SIDE+j*96);add(f'H {x} {y} {i} {j}',-99999 if v is None else 4*int((v/4+.5)//1))
            for i,tol in enumerate((12,48)):add(f'C {x} {y} {tol}',digest(entry(cv[i],x,y)))
            add(f'W {x*SIDE} {y*SIDE} {(x+1)*SIDE-1} {(y+1)*SIDE-1}',0);add('R','count')
            for a in range(3):
                for d in range(3):
                    for i,j in [(0,0),(127,127),(63,4)]:
                        v=tone(entry(b,x*3+a,y*3+d),i,j);add(f'T {x*SIDE+a*4096+32*i+16} {y*SIDE+d*4096+32*j+16}',-1 if v is None else v)
            add('R','same')
    got=run(probe,tmp,c,cmd);reads=0;assert len(got)==len(wanted)
    for a,b,q in zip(got,wanted,cmd):
        if b=='count':reads=int(a)
        elif b=='same':assert int(a)==reads,'Per-pixel card access'
        else:assert a==b,(q,a,b)
    run(probe,tmp,c,[],h='a'*64,rc=2)
    k=bytearray(c.read_bytes());k[64]^=1;struct.pack_into('<I',k,4092,zlib.crc32(k[:4092]));damaged=tmp/'bad.erg';damaged.write_bytes(k);run(probe,tmp,damaged,[],rc=2)
    # Damage a contour payload after installation. A partial set of strokes would be visible in the digest.
    raw=bytearray(cv[0]);f=tmp/'contour12.ecd';pos=next((x,y) for y in range(-3,1) for x in range(-4,1) if entry(raw,x,y)[0]);block=entry(raw,*pos)[0];off=raw.index(block,1024);raw[off]^=32;f.write_bytes(raw)
    assert run(probe,tmp,c,[f'C {pos[0]} {pos[1]} 12'])==['0 0 2166136261']
    return len(cmd)


def real(probe,work,baseline,out,allow_crop=False):
    windows=plan()['windows'];root=baseline/'FIELDATLAS';manifest=card.editions(root,check=False)[0][2];rail=card.object_at(root,manifest['layers']['europe-track']['sha256']);views={}
    specs=[('Walensee',9.207,47.120,6,65),('Liguria',8.29,44.23,40,52),('Glenfinnan',-5.439,56.872,30,68)]
    panel=Image.new('1',(2*548+540,1004),1);large=Font('Spleen24');small=Font('Spleen16')
    for k,(name,lon,lat,scale,angle) in enumerate(specs):
        X=round((lon-LON0)*MX);Y=round((lat-LAT0)*MY);a,b=X//SIDE,Y//SIDE
        i=next(i for i,w in enumerate(windows) for x,y,e,n in [w['chart_tiles_wsen_exclusive']] if x<=a<e and y<=b<n);r=work/f'r{i:02d}';sub=out/name;sub.mkdir(exist_ok=True)
        rect=windows[i]['chart_tiles_wsen_exclusive'];cropped=False
        if allow_crop and not (r/'paint.json').exists():
            # Run a small visual check while the other regional jobs are still in the scheduler.
            crop=sub/'crop';crop.mkdir(exist_ok=True);src=crop/'source'
            if not src.exists():src.symlink_to((r/'source').resolve())
            rect=(max(rect[0],a-4),max(rect[1],b-4),min(rect[2],a+5),min(rect[3],b+5));bbox=box(rect)
            pack.pack(src,crop/'height.egd',128,1,bbox);products(src,crop,bbox,1,card.digest(src/'source.json'));r=crop;cropped=True
        c=catalogue(sub,*rect,[r],11);h=oracle(r/'source');index=range(-3,4);pts=[(X//32+i*31,Y//32+j*38) for i in index for j in index];sides=[(32*x+16,32*y+16) for x,y in pts]
        cmds=[f'W {min(x for x,_ in sides)} {min(y for _,y in sides)} {max(x for x,_ in sides)} {max(y for _,y in sides)}']+[f'T {x} {y}' for x,y in sides];got=run(probe,sub,c,cmds);expected=[scalar(h,x,y) for x,y in sides];assert [int(w) for w in got[1:]]==[-1 if v is None else v for v in expected],name
        args=[probe,sub,c,card.digest(c),str(X),str(Y),str(scale),str(angle),out,name,rail];m=json.loads(subprocess.check_output(args));assert m['tracks'] and m['height_tiles'] and 1000<m['black_pixels']<220000,m
        assert (m['segments']==0)==(scale<10),m
        with Image.open(out/(name+'.pbm')) as img:panel.paste(img.crop((0,0,540,920)),(k*548,34))
        large.draw(panel,(k*548+5,4),name);small.draw(panel,(k*548+5,957),'Mapterhorn and its data providers · '+('32 m shade' if scale<10 else '200 m contours'));small.draw(panel,(k*548+5,978),'Rail © OpenStreetMap contributors · ODbL 1.0');m['cropped_source_window']=cropped;views[name]=m
    panel.save(out/'regional-relief.png',optimize=True);return views

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('probe',type=Path);p.add_argument('--work',type=Path);p.add_argument('--baseline',type=Path);p.add_argument('--out',type=Path);p.add_argument('--allow-crop',action='store_true');a=p.parse_args()
    with tempfile.TemporaryDirectory() as t:r={'fixture_queries':fixture(a.probe,Path(t))}
    if a.work:
        a.out.mkdir(parents=True,exist_ok=True);r['real_views']=real(a.probe,a.work,a.baseline,a.out,a.allow_crop)
    print(json.dumps(r,indent=2))
