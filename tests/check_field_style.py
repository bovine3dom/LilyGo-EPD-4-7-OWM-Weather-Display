#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare rendered pixels with the field map at identical cameras. All data and pictures stay on the host."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import numpy as np
from PIL import Image,ImageFilter
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'tools/field_atlas'))
import card
from font import Font
from mapterhorn_grid import LON0,LAT0,MX,MY

def camera(lon,lat,step,ux,uy):return (round((lon-LON0)*MX),round((lat-LAT0)*MY),step,ux,uy)
CASES={'walensee-close':camera(9.215,47.115,6,.9991540313,-.0411237851),'walensee':(16786,1325,40,.9991540313,-.0411237851),
       'ventimiglia':camera(7.6102,43.7926,12,.6,.8),'genova':camera(8.9212,44.4174,40,0,1)}

def check(stage,exe,out):
    out.mkdir(parents=True,exist_ok=True);root=stage/'FIELDATLAS';gen,_,m=card.editions(root,check=False)[0];assert gen>=6
    def obj(k):v=m['layers'][k]['sha256'];return card.object_at(root,v)
    cat=obj('field-detail-regions');assert card.digest(cat)==cat.stem
    p=subprocess.run([exe,root,cat,cat.stem,obj('europe-track'),ROOT/'firmware/atlas_pro',ROOT/'examples/field-atlas/switzerland/terrain-detail.bin',obj('europe-terrain'),out],text=True,capture_output=True,check=True,
                     input=''.join(' '.join(map(str,(name,*a)))+'\n' for name,a in CASES.items()))
    stats={n:{} for n in CASES}
    for row in p.stdout.splitlines():
        n,mode,*t=row.split();stats[n][mode]=dict(zip(('rail_records','labels','summits','water_segments','contour_segments','tiles','rail_level'),map(int,t)))
    results={};font=Font('Spleen24');small=Font('Spleen16');modes=['field','badge','eu-local-vectors','card-only']
    titles=['Swiss / Riviera flash','Badge with edition 6','EU relief + field vectors','Card layers alone'];W=540;H=920
    def get(n,mode):
        with Image.open(out/(n+'-'+mode+'.pbm')) as img:return img.crop((0,0,W,H)).convert('1')
    def bits(im):return ~np.asarray(im,dtype=bool)
    def metrics(aa,bb):
        a,b=bits(aa),bits(bb);ad=bits(aa.convert('L').filter(ImageFilter.MinFilter(3)));bd=bits(bb.convert('L').filter(ImageFilter.MinFilter(3)))
        return dict(field_ink=round(a.mean().item(),4),other_ink=round(b.mean().item(),4),pixels_changed=round((a!=b).mean().item(),5),
                    field_ink_near_other=round((a&bd).sum().item()/max(1,a.sum().item()),4),other_ink_near_field=round((b&ad).sum().item()/max(1,b.sum().item()),4))
    for n,a in CASES.items():
        ims=[get(n,k) for k in modes];ground=metrics(get(n,'field-ground'),get(n,'eu-ground'))
        outim=Image.new('1',(4*(W+8)-8,H+90),1)
        for i,(label,im) in enumerate(zip(titles,ims)):
            x=i*(W+8);font.draw(outim,(x+4,3),label);small.draw(outim,(x+4,30),f'{n} | {a[2]} chart m/px');outim.paste(im,(x,54))
        small.draw(outim,(3,H+60),'Relief: Mapterhorn and its data providers; Copernicus DEM. Rail and water: OpenStreetMap contributors. Names: GeoNames / OSM.');outim.save(out/(n+'-style.png'),optimize=True)
        assert stats[n]['field']['labels'] and stats[n]['field']['water_segments'] and stats[n]['card-only']['rail_records']
        for k in ('labels','summits','water_segments','rail_records'):assert stats[n]['badge'][k]==stats[n]['field'][k]==stats[n]['eu-local-vectors'][k]
        results[n]=dict(camera=a,field_vs_badge=metrics(ims[0],ims[1]),field_vs_eu_ground=ground,field_vs_eu_with_local_vectors=metrics(ims[0],ims[2]),counts=stats[n])
    return dict(edition=gen,scope='Same-camera 540 x 920 host framebuffers. Dilation uses a 1-pixel neighbourhood. No device I/O.',views=results)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('stage',type=Path);p.add_argument('probe',type=Path);p.add_argument('out',type=Path);a=p.parse_args();print(json.dumps(check(a.stage,a.probe,a.out),indent=2))
