#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build one region from its complete local source. Publish the completion record after the file checks."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import shutil
from terrain_detail_plan import plan
from card import digest


def write_json(path,value):
    tmp=path.with_suffix('.json.part');tmp.write_text(json.dumps(value,indent=2)+'\n');tmp.replace(path)


def build(work,i,phase,workers):
    from mapterhorn_pack import pack
    if not 1<=workers<=32:raise ValueError('Select 1 to 32 workers')
    p=plan();w=p['windows'][i];r=work/f'r{i:02d}';src=r/'source';origin=src/'source.json';checksum=digest(origin);m=json.loads(origin.read_bytes())['identity']
    pin=json.loads((work/'source-edition.json').read_bytes())
    if m['bbox']!=w['source_bbox'] or m['zoom']!=p['source_zoom'] or any(m[k]!=v for k,v in pin.items()):raise ValueError('Source region identity')
    with (r/(phase+'.lock')).open('a') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX);done=r/(phase+'.json');bbox=w['output_bbox']
        if done.exists():
            record=json.loads(done.read_bytes())
            if record['source']!=checksum or any(digest(r/k)!=v['sha256'] for k,v in record['files'].items()):raise ValueError('Recheck the recorded region')
            return
        if shutil.disk_usage(work).free<15<<30:raise OSError('Leave 15 GiB free on the host')
        if phase=='height':files={'height.egd':pack(src,r/'height.egd',128,workers,bbox)}
        else:
            from detail_paint import products
            height=json.loads((r/'height.json').read_text())
            if height['source']!=checksum or digest(r/'height.egd')!=height['files']['height.egd']['sha256']:raise ValueError('Height source')
            files=products(src,r,bbox,workers,checksum)
        write_json(done,dict(region=i,source=checksum,grid=w['chart_tiles_wsen_exclusive'],files=files))
        print(phase,i,{k:v['bytes'] for k,v in files.items()},flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('work',type=Path);p.add_argument('region',type=int,choices=range(20));p.add_argument('phase',choices=['height','paint']);a=p.parse_args()
    build(a.work,a.region,a.phase,int(os.environ.get('SOGOTF_THREADS','1')))
