#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Stream original OSM rail node pairs to a host spool. Keep node identities at bridges and crossings."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import resource
import struct
import tempfile
import time

EDGE=struct.Struct('<QQiiiiB') # canonical node IDs, lon/lat E5 for both, type and structures
KINDS=('rail','narrow_gauge','light_rail','tram','subway')
DEFAULT=(-25,34,48,72)

def sha(path):
    with path.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def box(values):
    w,s,e,n=(round(float(v)*100000) for v in values)
    if not -17900000<=w<e<=17900000 or not -8500000<=s<n<=8500000:raise ValueError('Select a non-wrapping WGS84 region within 85 degrees latitude')
    return w,s,e,n

def policy(t):
    k=t.get('railway');service=t.get('service','')
    if k not in KINDS or service not in ('','crossover') or t.get('area')=='yes':return None
    f=KINDS.index(k)
    if t.get('tunnel','no')!='no' or t.get('covered')=='yes':f|=8
    if t.get('bridge','no')!='no':f|=16
    return f|32 if service=='crossover' else f

def extract(path,origin,src_url,bounds,dst,allow_missing=False):
    import osmium
    started=time.monotonic();counts=Counter();types=Counter();ways=0
    if dst.exists() or dst.is_symlink():raise ValueError('Use a new spool directory')
    dst.parent.mkdir(parents=True,exist_ok=True)
    with osmium.io.Reader(origin,osmium.osm.NOTHING) as f:
        h=f.header();timestamp=h.get('osmosis_replication_timestamp') or '';generator=h.get('generator')
    with tempfile.TemporaryDirectory(dir=dst.parent,prefix='.rail-spool-') as name:
        scratch=Path(name);stage=scratch/'ready';stage.mkdir();w,s,e,n=bounds
        idx=scratch/'node-locations';src=osmium.FileProcessor(path,osmium.osm.NODE|osmium.osm.WAY).with_locations('sparse_file_array,'+str(idx))
        with (stage/'edges.bin').open('wb',buffering=512*1024) as out:
            for way in src.with_filter(osmium.filter.EntityFilter(osmium.osm.WAY)).with_filter(osmium.filter.KeyFilter('railway')):
                flag=policy(way.tags)
                if flag is None:continue
                ways+=1;before=None;used=False
                for nd in way.nodes:
                    if not nd.location.valid():
                        if not allow_missing:raise ValueError(f'OSM way {way.id} lacks coordinates for node {nd.ref}')
                        counts['missing_node_references']+=1;before=None;continue
                    k=nd.ref;x=(nd.location.x+50)//100;y=(nd.location.y+50)//100
                    if not 0<k<1<<40:raise ValueError('Node ID exceeds the card format')
                    if before:
                        j,u,v=before
                        if j!=k and min(x,u)<=e and max(x,u)>=w and min(y,v)<=n and max(y,v)>=s and abs(x-u)<=18000000:
                            out.write(EDGE.pack(j,k,u,v,x,y,flag) if j<k else EDGE.pack(k,j,x,y,u,v,flag))
                            types[KINDS[flag&7]]+=1;used=True
                            if flag&8:counts['tunnel_or_covered_pairs']+=1
                            if flag&16:counts['bridge_pairs']+=1
                            if (u,v)==(x,y):counts['coincident_at_e5']+=1
                    before=k,x,y
                if used:counts['ways_touching_box_candidates']+=1
        pairs=sum(types.values());assert (stage/'edges.bin').stat().st_size==pairs*EDGE.size
        origin_sha=sha(origin);meta=dict(format='osm-rail-spool-v1',source_url=src_url,source_sha256=origin_sha,source_timestamp=timestamp,
            source_generator=generator,rail_input_sha256=origin_sha if origin.samefile(path) else sha(path),bbox_e5=bounds,
            missing_allowed=allow_missing,ways_scanned=ways,pairs=pairs,by_type=dict(types),counts=dict(counts),sha256=sha(stage/'edges.bin'),
            attribution='© OpenStreetMap contributors, ODbL 1.0, https://www.openstreetmap.org/copyright')
        (stage/'spool.json').write_text(json.dumps(meta,sort_keys=True,indent=2,ensure_ascii=False)+'\n');stage.rename(dst)
    return dict(**meta,wall_seconds=round(time.monotonic()-started,2),peak_rss_kib=resource.getrusage(resource.RUSAGE_SELF).ru_maxrss)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('rail_pbf',type=Path);p.add_argument('output',type=Path)
    p.add_argument('--origin',type=Path,help='original PBF before the reference-preserving rail filter');p.add_argument('--source-url',required=True)
    p.add_argument('--bbox',nargs=4,default=DEFAULT);p.add_argument('--allow-missing',action='store_true',help='split ways at missing nodes; count gaps in the report')
    a=p.parse_args();print(json.dumps(extract(a.rail_pbf,a.origin or a.rail_pbf,a.source_url,box(a.bbox),a.output,a.allow_missing),indent=2,ensure_ascii=False))
