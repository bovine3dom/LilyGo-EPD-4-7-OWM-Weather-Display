#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Pack detailed OSM rails and four overview levels into one read-only SD object."""
import argparse
import hashlib
import json
from pathlib import Path
import resource
import struct
import subprocess
import tempfile
import time
from zlib import crc32
from rail_spool import EDGE,box,sha

PAGE=4096;DESC=struct.Struct('<IIHH');PG=struct.Struct('<4sIHH');HEAD=struct.Struct('<4sHH32s4iII');U=struct.Struct('<I')
TABLES=(('tiles',12),('links',24),('masks',132));LIMIT=1<<30

def pages(tmp,m,bounds):
    h=bytearray(PAGE);HEAD.pack_into(h,0,b'RLT1',1,3,bytes.fromhex(m['source_sha256']),*bounds,4096,4)
    layout=[];page=1;digest=hashlib.sha256()
    for i,(name,width) in enumerate(TABLES):
        path=tmp/name;cap=4080//width;n,rem=divmod(path.stat().st_size,width)
        if rem or n>=2**32:raise ValueError('Invalid tile table size')
        with path.open('rb') as f:
            while b:=f.read(1<<20):digest.update(b)
        DESC.pack_into(h,HEAD.size+i*DESC.size,page,n,width,cap);layout.append((page,n,width,cap,path));page+=(n+cap-1)//cap
    if page*PAGE>LIMIT:raise ValueError('Split this region at a tile boundary (1 GiB card object limit)')
    h[100:132]=digest.digest();h[132:164]=bytes.fromhex(m['rail_input_sha256'])
    # Page fences live in the header we already read. They bound the SD seeks for a new viewport.
    h[164:168]=b'RFI1'
    for k,i in enumerate((0,2)):
        pg,n,width,cap,path=layout[i];np=(n+cap-1)//cap;stride=max(1,(np+95)//96)
        with path.open('rb') as f:
            for j,first in enumerate(range(0,np,stride)):
                last=min(n,(first+stride)*cap)-1;f.seek(last*width);h[168+384*k+j*4:172+384*k+j*4]=f.read(4)
    seed=crc32(h[:-4]);U.pack_into(h,PAGE-4,seed)
    with (tmp/'ready').open('wb') as out:
        out.write(h)
        for i,(pg,n,width,cap,path) in enumerate(layout):
            with path.open('rb') as f:
                for j in range(0,n,cap):
                    used=min(cap,n-j);p=bytearray(PAGE);PG.pack_into(p,0,b'RLP1',pg,i,used)
                    block=f.read(used*width)
                    if len(block)!=used*width:raise ValueError('Short map table')
                    p[12:12+len(block)]=block;U.pack_into(p,PAGE-4,crc32(memoryview(p)[:-4],seed));out.write(p);pg+=1
    return {path.name:((n+cap-1)//cap)*PAGE for _,n,_,cap,path in layout}

def build(spool,dst,encoder,sort_rows=250000,bounds=None):
    start=time.monotonic();m=json.loads((spool/'spool.json').read_text());raw=spool/'edges.bin';outer=m['bbox_e5'];bounds=bounds or outer
    if not (outer[0]<=bounds[0]<bounds[2]<=outer[2] and outer[1]<=bounds[1]<bounds[3]<=outer[3]):raise ValueError('Select a box inside the source spool')
    if m['format']!='osm-rail-spool-v1' or raw.stat().st_size!=m['pairs']*EDGE.size or sha(raw)!=m['sha256']:raise ValueError('Spool differs from its manifest')
    if spool.resolve() in (dst.resolve(),*dst.resolve().parents):raise ValueError('Choose an output outside the spool')
    dst.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dst.parent,prefix='.rail-tiles-') as name:
        tmp=Path(name);stats=json.loads(subprocess.check_output([encoder.resolve(),raw,tmp,*map(str,bounds),str(sort_rows)],text=True))
        if stats['source_pairs']!=m['pairs']:raise ValueError('Incomplete map input')
        sizes=pages(tmp,m,bounds);(tmp/'ready').replace(dst)
    return dict(format='RLT1',source_url=m['source_url'],source_timestamp=m['source_timestamp'],source_sha256=m['source_sha256'],
                rail_input_sha256=m['rail_input_sha256'],spool_sha256=m['sha256'],attribution=m['attribution'],bbox_e5=bounds,
                source_missing_nodes=m['counts'].get('missing_node_references',0),byte_length=dst.stat().st_size,sha256=sha(dst),
                page_bytes=PAGE,table_bytes=sizes,**stats,wall_seconds=round(time.monotonic()-start,2),
                peak_process_rss_kib=max(resource.getrusage(k).ru_maxrss for k in (resource.RUSAGE_SELF,resource.RUSAGE_CHILDREN)))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('spool',type=Path);p.add_argument('output',type=Path);p.add_argument('encoder',type=Path)
    p.add_argument('--sort-rows',type=int,default=250000);p.add_argument('--bbox',nargs=4,help='optional smaller region, W S E N in degrees')
    a=p.parse_args();print(json.dumps(build(a.spool,a.output,a.encoder,a.sort_rows,box(a.bbox) if a.bbox else None),indent=2,ensure_ascii=False))
