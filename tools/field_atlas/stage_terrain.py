#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Prepare a new host directory with the active rail edition, relief and its source credits."""
import argparse
import json
import os
from pathlib import Path
import shutil
import tempfile
import card


def credits(rows,version):
    lines=['Field Atlas: European railway terrain','',f'Elevation: Mapterhorn {version} and its data providers.',
           'https://mapterhorn.com/attribution/', 'https://download.mapterhorn.com/attribution.json',
           'Field Atlas sampled the elevations on its map grid and rounded them to four metres.',
           'The badge draws the contours and slope shading from this grid.',
           'The source catalogue below gives the producers, source terms and links for this edition.','']
    for r in rows:lines.extend((r['name']+' ['+r['source']+']',r['producer'],r['license'],r['website'],r['license_pdf'],''))
    return '\n'.join(lines).encode()


def build(rail,area,target):
    if target.exists():raise ValueError('Select a new host staging directory')
    prior=card.editions(rail/'FIELDATLAS')
    if not prior or 'europe-track' not in prior[0][2]['layers']:raise ValueError('Select a verified rail edition')
    gen,slot,edition=prior[0]
    data=area/'europe.egd';report=area/'europe-report.json';source=area/'z8/source.json';catalogue=area/'z8/attribution.json'
    r=json.loads(report.read_bytes());rows=json.loads(catalogue.read_bytes());manifest=json.loads(source.read_bytes())
    if (r['bytes']!=data.stat().st_size or r['sha256']!=card.digest(data) or r['source_manifest_sha256']!=card.digest(source) or
        card.digest(catalogue)!=r['source']['credits_sha256'] or manifest['identity']!=r['source']):raise ValueError('Terrain identity')
    with data.open('rb') as f:header=f.read(512)
    if header[:4]!=b'EGD1' or header[32:64].hex()!=r['source_manifest_sha256']:raise ValueError('Terrain header')
    target.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent,prefix='.terrain-stage-') as name:
        mount=Path(name)/'ready';root=mount/'FIELDATLAS';root.mkdir(parents=True)
        for entry in edition['layers'].values():
            h=entry['sha256'];src=card.object_at(rail/'FIELDATLAS',h);dst=card.object_at(root,h);dst.parent.mkdir(parents=True,exist_ok=True)
            if dst.exists():continue
            try:os.link(src,dst)
            except OSError:shutil.copyfile(src,dst)
        fname=f'edition{slot}.json';shutil.copyfile(rail/'FIELDATLAS'/fname,root/fname)
        text=root/'Mapterhorn.txt';text.write_bytes(credits(rows,r['source']['version']))
        additions={'europe-terrain':data,'mapterhorn-catalogue':catalogue,'terrain-credits':text,'terrain-build':report}
        installed=card.install(mount,additions);current=card.editions(root)[0][2]
        if installed!=gen+1 or current['generation']!=installed or set(current['layers'])!=edition['layers'].keys()|additions.keys():raise ValueError('Staged edition')
        mount.rename(target)
    return dict(generation=installed,layer_count=len(current['layers']),layer_bytes=sum(e['bytes'] for e in current['layers'].values()),
                relief_bytes=r['bytes'],relief_sha256=r['sha256'],source_manifest_sha256=r['source_manifest_sha256'],
                providers=len(rows),credit_text_sha256=card.digest(target/'FIELDATLAS/Mapterhorn.txt'))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ('rail','area','target'):p.add_argument(arg,type=Path)
    a=p.parse_args();print(json.dumps(build(a.rail,a.area,a.target),indent=2))
