#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read an installed host edition through the C++ badge reader. Compare samples on both sides of every region seam."""
import argparse
import hashlib
import json
from pathlib import Path
from check_regional_relief import run,scalar,card,oracle,plan,SIDE
from detail_stage import KEYS


def check(stage,work,probe):
    root=stage/'FIELDATLAS';ed=card.editions(root);assert ed and ed[0][0]==6 and ed[1][0]==5
    gen,_,m=ed[0];prev=ed[1][2]['layers'];layers=m['layers'];ref=layers['field-detail-regions']['sha256'];cat=card.object_at(root,ref)
    assert layers.keys()>=prev.keys() and all(layers[k]==v for k,v in prev.items() if k!='terrain-credits')
    p=plan();windows=p['windows'];byxy={};oracles=[];cmd=[];wanted=[];seams=[]
    for i,w in enumerate(windows):
        x,y,e,n=w['chart_tiles_wsen_exclusive'];byxy[x,y]=i;h=oracle(work/f'r{i:02d}/source');oracles.append(h);tx,ty=(x+e)//2,(y+n)//2
        for a,b in [(0,0),(64,64),(128,128)]:
            v=h(tx*SIDE+a*96,ty*SIDE+b*96);cmd.append(f'H {tx} {ty} {a} {b}');wanted.append(-99999 if v is None else v)
        X=tx*SIDE+3152;Y=ty*SIDE+3376;cmd.extend([f'W {X} {Y} {X} {Y}',f'T {X} {Y}']);v=scalar(h,X,Y);wanted.extend([0,-1 if v is None else v]);
    for i,w in enumerate(windows):
        x,y,e,n=w['chart_tiles_wsen_exclusive'];tx,ty=(x+e)//2,(y+n)//2
        for j,one,two,xy in [(byxy.get((e,y)),(e-1,ty,128,63),(e,ty,0,63),(e*SIDE,ty*SIDE+63*96)),
                             (byxy.get((x,n)),(tx,n-1,59,128),(tx,n,59,0),(tx*SIDE+59*96,n*SIDE))]:
            if j is None:continue
            v=oracles[i](*xy);assert oracles[j](*xy)==v
            for row in (one,two):cmd.append('H %d %d %d %d'%row);wanted.append(-99999 if v is None else v)
            seams.append(len(cmd)-2)
    # Each source oracle retains at most 12 WebP tiles. Release those before starting the firmware host process.
    del oracles
    got=run(probe,root,cat,cmd);assert len(got)==len(wanted)
    for i,(a,b) in enumerate(zip(got,wanted)):
        tolerance=2.001 if cmd[i].startswith('H ') and b!=-99999 else 0  # 4 m quantisation
        assert abs(int(a)-b)<=tolerance,(cmd[i],a,b)
    assert len(seams)==31 and all(got[k]==got[k+1] for k in seams)
    grouped={k:sum(layers[f'field-{k}-{i:02d}']['bytes'] for i in range(len(windows))) for k in KEYS}
    counts={}
    for k in ('shade.esd','contour12.ecd','contour48.ecd'):
        counts[k]=sum(json.loads((work/f'r{i:02d}/paint.json').read_bytes())['files'][k]['fallback'] for i in range(len(windows)))
    return dict(scope='Verified local card edition and host build of the badge reader. Physical card timing pending.',generation=gen,
                canonical_sha256=hashlib.sha256(card.body(m)).hexdigest(),objects=len(layers),active_bytes=sum(v['bytes'] for v in layers.values()),
                field_detail_bytes=grouped,dense_tile_fallbacks=counts,charted_tiles=p['grid_tiles'],regions=p['regions'],matched_seams=len(seams),
                reader_queries=len(cmd),timetable_sha256=layers['europe-stations']['sha256'])

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('stage',type=Path);p.add_argument('work',type=Path);p.add_argument('probe',type=Path);a=p.parse_args();print(json.dumps(check(a.stage,a.work,a.probe),indent=2))
