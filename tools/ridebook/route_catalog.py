#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Encode a reusable, distance-indexed curve catalogue on the host from a verified Nigiri rail cut."""
import argparse
import hashlib
import json
from pathlib import Path
import resource
import struct
import subprocess
import tempfile
import time

POINT=struct.Struct('<iiII') # E6 latitude and longitude, cm from shape start, largest source gap since previous vertex (cm)

def sha(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def entries(directory):
    result={};end=0
    with (directory/'index.tsv').open(encoding='ascii') as f:
        for row in f:
            name,start,count,length,original=row.rstrip('\n').split('\t');start,count,length,original=map(int,(start,count,length,original))
            if name in result or start!=end or not 2<=count<=original or length<=0:raise ValueError('Invalid curve catalogue index')
            result[name]=(start,count,length);end=start+count
    if end*POINT.size!=(directory/'points.bin').stat().st_size:raise ValueError('Truncated curve catalogue')
    return result

def build(source,output,encoder,error_m=8):
    start=time.monotonic();m=json.loads((source/'rail-manifest.json').read_text())
    if m['format']!='nigiri-rail-gtfs-v1' or not m['geometry']:raise ValueError('Supply the rail subset built with --shapes')
    if output.exists() or output.is_symlink() or source.resolve() in output.resolve().parents:raise ValueError('Choose a new catalogue directory outside the source')
    path=source/'shapes.txt';expected=m['files']['shapes.txt']
    if path.stat().st_size!=expected['bytes'] or sha(path)!=expected['sha256']:raise ValueError('Rail shapes differ from their manifest')
    output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent,prefix='.curves-') as tmp:
        stage=Path(tmp)/'ready';stage.mkdir()
        stats=json.loads(subprocess.check_output([str(encoder.resolve()),str(path),str(stage/'index.tsv'),str(stage/'points.bin'),str(error_m)],text=True))
        if stats['source_points']!=m['counts']['rows']['shapes.txt'] or len(entries(stage))!=stats['shapes'] or stats['shapes']!=m['counts']['shapes_copied']:
            raise ValueError('Curve catalogue differs from the rail manifest')
        files={f.name:{'bytes':f.stat().st_size,'sha256':sha(f)} for f in sorted(stage.iterdir())}
        meta=dict(format='nigiri-curve-catalog-v1',edition=m['edition'],rail_manifest_sha256=sha(source/'rail-manifest.json'),
                  shapes_sha256=expected['sha256'],error_m=error_m,**stats,files=files)
        (stage/'catalog.json').write_text(json.dumps(meta,sort_keys=True,indent=2)+'\n');stage.rename(output)
    return dict(**meta,wall_seconds=round(time.monotonic()-start,2),peak_process_rss_kib=max(resource.getrusage(w).ru_maxrss for w in (resource.RUSAGE_SELF,resource.RUSAGE_CHILDREN)))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ('source','output','encoder'):p.add_argument(arg,type=Path)
    p.add_argument('--error-m',type=int,default=8)
    a=p.parse_args();print(json.dumps(build(a.source,a.output,a.encoder,a.error_m),indent=2))
