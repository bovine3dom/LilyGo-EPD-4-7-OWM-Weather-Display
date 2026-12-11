#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Draw European card scenery through the production renderer on the VM. Use public test locations."""
import argparse
import json
from pathlib import Path
import subprocess as sp
import sys
from PIL import Image
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'tools/field_atlas'))
import card
from font import Font
from mapterhorn_grid import LAT0,LON0,MX,MY
VIEWS=(('oban','Oban',-5.475,56.416,12,.6,.8),('flam','Flåm',7.115,60.864,18,0,1),('glenfinnan','Glenfinnan',-5.449,56.870,30,0,1),
       ('walensee','Walensee',LON0+16786/MX,LAT0+1325/MY,40,.9991540313,-.0411237851),('genova','Genova',8.9212,44.4174,40,0,1),('brighton','Brighton',-.140,50.824,8,0,1))
def build(stage,scenery,exe,out):
    root=stage/'FIELDATLAS';_,_,m=card.editions(root,check=False)[0]
    def obj(k):return card.object_at(root,m['layers'][k]['sha256'])
    cat=obj('field-detail-regions');out.mkdir(parents=True,exist_ok=True)
    cams=''.join(f'{key} {round((lon-LON0)*MX)} {round((lat-LAT0)*MY)} {z} {u} {v}\n' for key,_,lon,lat,z,u,v in VIEWS)
    run=sp.run([exe,scenery,out,root,cat,obj('europe-track'),obj('europe-terrain'),ROOT/'firmware/atlas_pro',cat.stem],input=cams,text=True,check=True,capture_output=True)
    rows={key:{'placed':[]} for key,*_ in VIEWS};font=Font('Spleen24');small=Font('Spleen16');gallery=Image.new('1',(540*3+12,920+56),1)
    for line in run.stdout.splitlines():
        tag,key,*v=line.split(' ');s=rows[key]
        if tag=='N':s['placed'].append([int(v[0]),' '.join(v[1:])]);continue
        assert tag=='S';s.update(zip(('tiles','scenery_bytes','shore_and_river_segments','card_labels','card_summits','badge_rail','badge_water','badge_labels'),map(int,v)))
    for key,label,_,_,_,_,_ in VIEWS:
        v=rows[key];assert v['card_labels'] and v['badge_rail'] and v['scenery_bytes']<3<<20,(key,v)
        if key in ('oban','flam','brighton'):
            assert v['badge_water'] and v['badge_labels']==v['card_labels'] and v['badge_labels']>2,(key,v)
            with Image.open(out/(key+'-badge.pbm')) as badge, Image.open(out/(key+'-card.pbm')) as separate:
                assert badge.crop((0,0,540,920)).tobytes()==separate.crop((0,0,540,920)).tobytes(),key
                j=('oban','flam','brighton').index(key)*546;gallery.paste(badge.crop((0,0,540,920)),(j,28));font.draw(gallery,(j+5,1),label)
    small.draw(gallery,(3,953),'Rail: OpenStreetMap contributors. Relief: Mapterhorn and its providers. Water: Natural Earth / OSM. Names: GeoNames (CC BY 4.0).');gallery.save(out/'coasts-and-names.png',optimize=True)
    return rows
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('stage',type=Path);p.add_argument('scenery',type=Path);p.add_argument('probe',type=Path);p.add_argument('out',type=Path);a=p.parse_args();print(json.dumps(build(a.stage,a.scenery,a.probe.resolve(),a.out),indent=2,ensure_ascii=False))
