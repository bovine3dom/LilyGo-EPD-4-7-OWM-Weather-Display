#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check every scenery tile and publish the next card edition on the build host."""
import argparse
import contextlib
import sys
import hashlib
import json
import mmap
from pathlib import Path
import shutil
import struct
import subprocess as sp
import tempfile
import zlib
import card
from detail_stage import link

CREDITS='''European scenery\n\nPlace, station, water and summit names: GeoNames (https://www.geonames.org/).\nCreative Commons Attribution 4.0: https://creativecommons.org/licenses/by/4.0/\nField Atlas selects and ranks features, transliterates names for the badge font,\nand groups labels by location and scale. Printed summit heights use the gazetteer elevation.\n\nOcean, lake and river geometry: Natural Earth 1:10m, version 5.1.2 (public domain).\nhttps://www.naturalearthdata.com/ and https://github.com/nvkelso/natural-earth-vector\nField Atlas projects, simplifies, clips and quantises the original geometry.\n'''

def check(file):
    def require(ok):
        if not ok:raise ValueError('Check the ESC1 geometry, directory and payload checksums')
    with file.open('rb') as f,mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as b:
        magic,version,levels,size,base,crs=struct.unpack_from('<4sHHIII',b);tag=zlib.crc32(b[:508]);require((magic,version,levels,size,crs,tag)==(b'ESC1',1,3,len(b),0x43484731,struct.unpack_from('<I',b,508)[0]));spans=[];page=1
        for i in range(3):
            x,y,nx,ny,start=struct.unpack_from('<hhHHI',b,20+i*12);require(-512<=x<=512 and -512<=y<=512 and 1<=nx<=512 and 1<=ny<=512 and start==page)
            for _ in range((nx*ny+40)//41):
                h=b[512*page:512*(page+1)];require(len(h)==512 and struct.unpack_from('<4sII',h)==(b'ESI2',page,tag) and zlib.crc32(h[:508])==int.from_bytes(h[508:],'little'));page+=1
                for off,n,crc in struct.iter_unpack('<III',h[12:504]):
                    if n:
                        require(base<=off and 5<=n<=512*1024 and off+n<=size and zlib.crc32(b[off:off+n])==crc);spans.append((off,n))
                    else:require(not off and crc<=1)
        require(page*512==base)
        for off,n in sorted(spans):require(off==base);base+=n
        require(base==size);return len(spans)

def stage(baseline,work):
    old=card.editions(baseline/'FIELDATLAS')[0];gen,slot,m=old;ref=json.loads((Path(__file__).resolve().parents[2]/'examples/field-atlas/europe/region-edition.json').read_bytes())
    if gen!=6 or hashlib.sha256(card.body(m)).hexdigest()!=ref['canonical_sha256']:raise ValueError('Select the verified detailed edition 6')
    pack=work/'europe.esc';meta=json.loads((work/'scenery.json').read_bytes());names=json.loads((work/'names.json').read_bytes());views=json.loads((work/'view-checks.json').read_bytes())
    if meta['sha256']!=card.digest(pack) or meta['bytes']!=pack.stat().st_size or meta['stats']['labels_0']!=sum(names['counts'].values()) or not views.get('oban',{}).get('badge_water'):raise ValueError('Check the input and badge reader first')
    blocks=check(pack);note=work/'Scenery.txt';note.write_text(CREDITS+('\nClose and regional ocean: © OpenStreetMap contributors (ODbL 1.0), processed with OSMCoastline by FOSSGIS e.V.\nhttps://osmdata.openstreetmap.de/data/water-polygons.html\nField Atlas simplifies, merges, tiles and quantises the water polygons.\n' if 'osm-ocean' in meta['sources'] else ''));record=work/'scenery-build.json';record.write_bytes(card.body(dict(pack=meta,names=names,views=views))+b'\n')
    layers={'europe-scenery':pack,'scenery-credits':note,'scenery-build':record};target=work/'card-ready';base=baseline/'FIELDATLAS'
    def device(root,slot):
        line=sp.check_output([work/'probe','edition',root/f'edition{slot}.json'],text=True).split()
        if line!=['7',str(meta['bytes']),meta['sha256']]:raise ValueError('Badge manifest reader selected a different object')
    if not target.exists():
        with tempfile.TemporaryDirectory(dir=work,prefix='.scenery-stage-') as t:
            mount=Path(t)/'ready';root=mount/'FIELDATLAS';root.mkdir(parents=True)
            for v in m['layers'].values():link(card.object_at(base,v['sha256']),card.object_at(root,v['sha256']))
            shutil.copyfile(base/f'edition{slot}.json',root/f'edition{slot}.json');(root/'credits').mkdir();shutil.copyfile(note,root/'credits/Scenery.txt')
            for k,v in layers.items():link(v,card.object_at(root,card.digest(v)))
            with contextlib.redirect_stdout(sys.stderr):installed=card.install(mount,layers)
            if installed!=7 or (root/f'edition{1-slot}.json').stat().st_size>16384:raise ValueError('Manifest limit')
            device(root,1-slot);mount.rename(target);card.sync_dir(work)
    gen,current,active=card.editions(target/'FIELDATLAS')[0];device(target/'FIELDATLAS',current)
    if gen!=7 or any(active['layers'][k]!=v for k,v in m['layers'].items()) or any(active['layers'][k]['sha256']!=card.digest(v) for k,v in layers.items()):raise ValueError('Staged edition differs')
    return dict(generation=gen,canonical_sha256=hashlib.sha256(card.body(active)).hexdigest(),objects=len(active['layers']),active_bytes=sum(v['bytes'] for v in active['layers'].values()),
        scenery_bytes=meta['bytes'],scenery_sha256=meta['sha256'],checked_blocks=blocks,geonames=names['counts'],views={k:{i:j for i,j in v.items() if i!='placed'} for k,v in views.items()})
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('baseline',type=Path);p.add_argument('work',type=Path);a=p.parse_args();print(json.dumps(stage(a.baseline,a.work),indent=2))
