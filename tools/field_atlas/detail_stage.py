#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Verify all 20 finished regions and publish one complete edition under the VM work directory."""
import argparse
import hashlib
import json
import mmap
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib
import card
from detail_region import write_json
from terrain_detail_plan import plan

ORDER=('height.egd','shade.esd','contour12.ecd','contour48.ecd');KEYS=('heights','shade','contour12','contour48')
SPEC=((b'EGD1',b'EGI1',12288,0),(b'ESD1',b'ESI1',4096,0),(b'ECD1',b'ECI1',12288,12),(b'ECD1',b'ECI1',12288,48))
HEAD=struct.Struct('<4sHHhhHHBBHIII32s');ENTRY=struct.Struct('<IIHh')

def check(path,spec,rect,source,zoom=11):
    magic,leaf,side,tol=spec;k=12288//side;x,y,e,n=rect;nx=(e-x)*k;ny=(n-y)*k;nt=nx*ny;pages=(nt+40)//41;base=(1+pages)*512
    with path.open('rb') as f,mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as m:
        h=m[:512];tag=zlib.crc32(h[:508]);meta=HEAD.unpack_from(h)
        if meta!=(magic,1,side,x*k,y*k,nx,ny,128,zoom,tol,len(m),base,0x43484731,source) or len(m)>1<<30 or int.from_bytes(h[508:],'little')!=tag:raise ValueError(f'Bad header: {path}')
        expected=base;spans=[]
        for p in range(pages):
            b=m[512*(p+1):512*(p+2)];hdr=struct.unpack_from('<4sII',b)
            if hdr!=(leaf,p,tag) or zlib.crc32(b[:508])!=int.from_bytes(b[508:],'little'):raise ValueError(f'Bad directory: {path}')
            for i in range(min(41,nt-41*p)):
                off,crc,size,v=ENTRY.unpack_from(b,12+12*i)
                if size:
                    if off<base or off+size>len(m) or zlib.crc32(m[off:off+size])!=crc:raise ValueError(f'Bad data: {path}')
                    if (magic==b'EGD1' and (v or size>40000)) or (magic==b'ESD1' and (v not in range(4) or size>6144)) or (magic==b'ECD1' and (v not in (0,2) or size<3)):raise ValueError('Block encoding')
                    spans.append((off,size))
                elif off or crc or not (v==-32768 or (magic==b'EGD1' and -3000<=v<=2400) or (magic==b'ESD1' and 0<=v<=3) or (magic==b'ECD1' and v in (-1,0))):raise ValueError('Empty block')
        for off,size in sorted(spans):
            if off!=expected:raise ValueError('Payload overlap or gap')
            expected+=size
        if expected!=len(m):raise ValueError('Trailing payload')
        return {'bytes':len(m),'sha256':hashlib.sha256(m).hexdigest()}


def link(src,dst):
    dst.parent.mkdir(parents=True,exist_ok=True)
    if dst.exists():return
    try:os.link(src,dst)
    except OSError:shutil.copyfile(src,dst)


def build(work,baseline,probe=None):
    work=work.resolve();base=baseline/'FIELDATLAS';old=card.editions(base);ref=json.loads((Path(__file__).resolve().parents[2]/'examples/field-atlas/europe/terrain-edition.json').read_text())
    if not old or old[0][0]!=5 or hashlib.sha256(card.body(old[0][2])).hexdigest()!=ref['edition']['canonical_sha256']:raise ValueError('Select the verified baseline edition 5')
    gen,slot,prev=old[0];target=work/'card-ready';p=plan();pin=json.loads((work/'sources-complete.json').read_text());source_id=hashlib.sha256(card.body(pin['source'])).digest()
    layers={};whole=bytearray(4096);x,y,e,n=p['windows'][0]['chart_tiles_wsen_exclusive'];_,_,east,north=p['windows'][-1]['chart_tiles_wsen_exclusive']
    struct.pack_into('<4sHHHHhhHHHH',whole,0,b'ERG1',1,p['regions'],12288,96,x,y,east-x,north-y,(east-x+95)//96,(north-y+95)//96);whole[24]=p['source_zoom'];whole[32:64]=source_id
    summary=[]
    for i,w in enumerate(p['windows']):
        r=work/f'r{i:02d}';src=r/'source/source.json';ident=json.loads(src.read_bytes())['identity'];sid=card.digest(src);rect=w['chart_tiles_wsen_exclusive']
        if ident['zoom']!=p['source_zoom'] or ident['bbox']!=w['source_bbox'] or any(ident[k]!=v for k,v in pin['source'].items()):raise ValueError('Wrong source region')
        record={}
        for phase in ('height','paint'):
            v=json.loads((r/(phase+'.json')).read_text())
            if (v['region'],v['source'],v['grid'])!=(i,sid,rect):raise ValueError('Region provenance')
            record.update(v['files'])
        at=64+184*i;struct.pack_into('<hhhh32s',whole,at,*rect,bytes.fromhex(sid));objects={}
        for j,(name,spec) in enumerate(zip(ORDER,SPEC)):
            meta=check(r/name,spec,rect,bytes.fromhex(sid));key=f'field-{KEYS[j]}-{i:02d}';layers[key]=r/name
            if any(record[name][k]!=v for k,v in meta.items()):raise ValueError(f'Region checksum: {r/name}')
            struct.pack_into('<I32s',whole,at+40+36*j,meta['bytes'],bytes.fromhex(meta['sha256']));objects[key]=meta
        summary.append(dict(region=i,grid=rect,source_sha256=sid,objects=objects))
    struct.pack_into('<I',whole,4092,zlib.crc32(whole[:4092]));(work/'regions.erg').write_bytes(whole)
    write_json(work/'detail-build.json',dict(source=pin,regions=summary,shade_m=32,height_m=96,contour_interval_m=200,simplification_m=[12,48]))
    layers.update({'field-detail-regions':work/'regions.erg','field-detail-build':work/'detail-build.json'})
    text=card.object_at(base,prev['layers']['terrain-credits']['sha256']).read_text();text=text.replace('The badge draws the contours and slope shading from this grid.',
        'The detailed edition also stores slope tones from interpolated source heights and simplified 200 m contours from the 96 m grid.')
    note=work/'Mapterhorn.txt';note.write_text(text);layers['terrain-credits']=note
    def reader(mount):
        if probe:
            test=Path(__file__).resolve().parents[2]/'tests/check_detail_edition.py'
            report=json.loads(subprocess.check_output([sys.executable,test,mount,work,probe.resolve()]))
            write_json(work/'edition-reader-check.json',report)
    if target.exists():
        current=card.editions(target/'FIELDATLAS')
        if not current or current[0][0]!=gen+1 or any(current[0][2]['layers'].get(k,{}).get('sha256')!=card.digest(v) for k,v in layers.items()):raise ValueError('Existing target differs')
        reader(target);return current[0][2]
    with tempfile.TemporaryDirectory(prefix='.region-stage-',dir=work) as t:
        mount=Path(t)/'ready';root=mount/'FIELDATLAS';root.mkdir(parents=True)
        for v in prev['layers'].values():link(card.object_at(base,v['sha256']),card.object_at(root,v['sha256']))
        for k,path in layers.items():link(path,card.object_at(root,card.digest(path)))
        shutil.copyfile(base/f'edition{slot}.json',root/f'edition{slot}.json');shutil.copyfile(note,root/'Mapterhorn.txt')
        installed=card.install(mount,layers);active=card.editions(root)[0][2]
        if installed!=gen+1 or active['generation']!=installed or set(active['layers'])!=set(prev['layers'])|set(layers):raise ValueError('Incomplete edition')
        if (root/f'edition{1-slot}.json').stat().st_size>16384:raise ValueError('Device manifest limit')
        reader(mount);mount.rename(target);card.sync_dir(work)
    return active

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('work',type=Path);p.add_argument('baseline',type=Path);p.add_argument('--probe',type=Path,help='Run the badge reader on the temporary edition before publication');a=p.parse_args();m=build(a.work,a.baseline,a.probe)
    print(json.dumps({'generation':m['generation'],'objects':len(m['layers']),'bytes':sum(v['bytes'] for v in m['layers'].values())}))
