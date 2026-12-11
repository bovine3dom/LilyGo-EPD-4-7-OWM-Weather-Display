#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Stage and verify the checked European rail layers in an ordinary host directory. Keep source keys offline."""
import argparse
import contextlib
import gzip
import io
import json
from pathlib import Path
import shutil
import sys
import tempfile
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/field_atlas'))
from card import digest,editions,install
def get(path):return json.loads(path.read_text())
def stage(c,d,full):
    mount=d/'rail-card-sandbox';mount.mkdir(exist_ok=True)
    uk=d/'isles-geofabrik-261209'
    eu=d/'europe-geofabrik-261209'
    physical=eu/'map.rlt' if full else d/'transport-europe.rlt'
    m=get(eu/'map-report.json' if full else d/'transport-europe-map.json')
    checks=get(d/('full-europe-replay.json' if full else 'transport-europe-replay.json'))
    um=get(uk/'map-report.json');uc=get(d/'isles-map-replay.json');curve=get(c/'europe-curves.json');station=get(c/'europe-meta.json')
    scope='Geofabrik Europe rail ways inside the edition bounds' if full else 'February transport selection, Europe window; partial track coverage'
    paths={};meta={}
    def add(k,p,h,info):
        if digest(p)!=h:raise ValueError(k+': object hash differs from build record')
        paths[k]=p;meta[k]=info|dict(bytes=p.stat().st_size,sha256=h)
    for k,obj,rep,oracle,note in [('britain-ireland-rails',uk/'map.rlt',um,uc,'Geofabrik Britain and Ireland rail ways'),
                                    ('europe-track',physical,m,checks,scope)]:
        if oracle['source_sha256']!=rep['source_sha256'] or not oracle['cases'] or any(p.get('example_connected_track',True) is None for p in oracle['cases']):
            raise ValueError(k+': real track checks incomplete')
        add(k,obj,rep['sha256'],{a:rep[a] for a in ('format','source_url','source_timestamp','source_sha256','bbox_e5','attribution')}|dict(scope=note))
    if station['source_edition']!=curve['edition']:raise ValueError('Station and route editions differ')
    add('europe-stations',c/'europe.rns2',curve['station_sha256'],station)
    add('europe-curves',c/'europe.rgp',curve['sha256'],{k:curve[k] for k in ('format','edition','station_sha256')})
    for k,name,test in [('great-britain-times','gb-archive','gb-archive-replay'),('irish-rail-times','nta-ireland','nta-replay'),
                         ('northern-ireland-times','ni-rail','ni-replay')]:
        src=get(d/(name+'.json'));r=get(d/(test+'.json'))
        bases={c['basis'] for c in r['cases'] if c['through_runs']}
        if r['object_sha256']!=src['object_sha256'] or 'published' not in bases or (('usual' in bases)!=bool(src['recurring_runs'])):
            raise ValueError(k+': source replay missing')
        add(k,d/(name+'.rnc'),src['object_sha256'],dict(format=src['manifest']['profile'].split('-')[0],edition=src['pack']['edition'],manifest=src['manifest'],reference_months=src['reference_months']))
    with tempfile.TemporaryDirectory(dir=d) as td:
        tmp=Path(td);credits=tmp/'credits.csv.gz'
        with (c/'world-times-v1/attributions.txt').open('rb') as src,credits.open('wb') as fp,gzip.GzipFile(filename='',mode='wb',fileobj=fp,mtime=0) as out:
            shutil.copyfileobj(src,out)
        meta_path=tmp/'sources.json';meta_path.write_text(json.dumps(dict(layers=meta),sort_keys=True,ensure_ascii=False,indent=2)+'\n')
        paths.update({'rail-sources':meta_path,'rail-notices':ROOT/'examples/field-atlas/europe/rail-sources.md','planet-rail-credits':credits})
        with contextlib.redirect_stdout(io.StringIO()):generation=install(mount,paths)
    result=editions(mount/'FIELDATLAS')[0][2]
    if result['generation']!=generation or set(result['layers'])!=set(paths):raise ValueError('Incomplete host edition')
    return dict(scope=scope,sandbox='rail-card-sandbox',layer_bytes=sum(e['bytes'] for e in result['layers'].values()),verified=result)
if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('timetable_work',type=Path);a.add_argument('map_work',type=Path)
    a.add_argument('--full',action='store_true',help='use the checked full Geofabrik Europe layer')
    p=a.parse_args();print(json.dumps(stage(p.timetable_work,p.map_work,p.full),indent=2))
