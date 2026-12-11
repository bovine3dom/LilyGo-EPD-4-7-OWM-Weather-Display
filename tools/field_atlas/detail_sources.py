#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Fetch one pinned source edition on the build host. The only remote address belongs to Mapterhorn."""
import argparse
import fcntl
import json
from pathlib import Path
import shutil
from terrain_detail_plan import plan
from mapterhorn_extract import run, publish, jsonbytes

BASELINE=Path(__file__).resolve().parents[2]/'examples/field-atlas/europe/terrain-edition.json'
# Start with the Swiss/Riviera and British reference views. Region numbers retain the row-major chart order.
ORDER=(7,2,11,6,12,1,3,8,16,17,0,4,5,9,10,13,14,15,18,19)

def origin(work,i):return work/f'r{i:02d}'/'source'

def sources(work,max_mib):
    p=plan();pin=json.loads(BASELINE.read_bytes())['terrain']['source'];work=work.resolve();work.mkdir(parents=True,exist_ok=True)
    if sorted(ORDER)!=list(range(p['regions'])):raise ValueError('Region plan changed')
    with (work/'source.lock').open('a') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        common=work/'webp-cache';common.mkdir(exist_ok=True);journal=work/'source-ranges.jsonl';journal.touch()
        identity={k:pin[k] for k in ('url','etag','bytes','version','catalogue_md5','credits_sha256')}
        key=work/'source-edition.json'
        if key.exists() and key.read_bytes()!=jsonbytes(identity):raise ValueError('Select a new work directory')
        publish(key,jsonbytes(identity));pending=[]
        for i in ORDER:
            src=origin(work,i);src.mkdir(parents=True,exist_ok=True);bbox=p['windows'][i]['source_bbox'];done=src/'source.json'
            for path,target in [(src/'tiles',common),(src/'checked.jsonl',journal)]:
                if path.is_symlink() and path.resolve()==target:continue
                if path.exists() or path.is_symlink():raise ValueError('Unexpected cache path')
                path.symlink_to(target)
            if done.exists():
                old=json.loads(done.read_bytes())['identity']
                if old['bbox']!=bbox or old['zoom']!=p['source_zoom'] or any(old[k]!=v for k,v in identity.items()):raise ValueError('Region identity changed')
                continue
            if shutil.disk_usage(work).free<20<<30:raise OSError('Leave 20 GiB free on the host')
            print(f'REGION {i:02} source start',flush=True)
            try:run(src,bbox,p['source_zoom'],True,max_mib,pin)
            except OSError as e:print(f'REGION {i:02} source interrupted: {e}',flush=True);pending.append(i);continue
            print(f'REGION {i:02} source complete',flush=True)
        if pending:raise RuntimeError(f'Resume these source windows: {pending}')
        publish(work/'sources-complete.json',jsonbytes(dict(regions=p['regions'],source=identity)))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('work',type=Path);p.add_argument('--fetch',action='store_true',required=True)
    p.add_argument('--max-mib-per-region',type=int,required=True);a=p.parse_args();sources(a.work,a.max_mib_per_region)
