# SPDX-License-Identifier: GPL-3.0-only
"""Replay Zürich–Chur on the host. No network or board is needed."""
import argparse
import csv
import itertools
import json
import math
import subprocess
import xml.etree.ElementTree as ET
from pathlib import Path

import numpy as np
from PIL import Image
from pack import Atlas
from render import Renderer,W,H,MH
from simulate import Trip,simulate


def metric(values,q):return round(float(np.percentile(values,q)),2) if len(values) else None


def report(atlas,trip,truth,rows,fix_xy):
    pans=[r['t'] for r in rows if r['pan']]; off=nearest=fixes=stopped_pans=0; along=[]; position=[]; baseline=[]
    gap_runs=[]
    for valid,group in itertools.groupby(enumerate(truth),key=lambda p:p[1][-1]):
        part=list(group)
        if not valid:gap_runs.append([part[0][0],part[-1][0]+1,None])
    for r in rows:
        t=r['t'];s,x,y,_,v,valid=truth[min(int(t),len(truth)-1)]
        if r['pan'] and t and not v:stopped_pans+=1
        if not r['fix']:continue
        fixes+=1; e=int(r['edge']);n=int(r['nearest']);off+=e not in trip.reference;nearest+=n not in trip.reference
        i=trip.index(s); predicted_s=trip.chainage(r['x'],r['y'],range(max(0,i-12),min(len(trip.edges),i+13)))
        along.append(abs(predicted_s-s));dist=math.hypot(r['x']-x,r['y']-y);position.append(dist)
        if n>=0:
            a,b,_=atlas.edges[n]; p,q=atlas.nodes[a],atlas.nodes[b];dx=q[0]-p[0];dy=q[1]-p[1]
            # Compare at the same noisy fix, projected onto the nearest segment.
            fx,fy=fix_xy[int(t)];u=min(1,max(0,((fx-p[0])*dx+(fy-p[1])*dy)/(dx*dx+dy*dy)))
            baseline.append(math.hypot(p[0]+u*dx-x,p[1]+u*dy-y))
        for gap in gap_runs:
            if gap[2] is None and t>=gap[1] and e in trip.reference and dist<25:gap[2]=round(t-gap[1],1)
    steady=[b-a for a,b in zip(pans,pans[1:]) if all(z[4]>=32 and z[-1] for z in truth[int(a):int(b)+1])]
    return {'scenario':'Synthetic 1 Hz GNSS, 7 m per-axis noise, 120 km/h cruise; display clock 10 Hz',
            'route_km':round(trip.s[-1]/1000,3),'duration_s':len(truth)-1,'fixes':fixes,
            'pack_bytes':8+16*len(atlas.parts)+sum(map(len,atlas.parts.values())),
            'layer_bytes':{k:len(v) for k,v in atlas.parts.items()},'rail_segments':len(atlas.edges),'terrain_tiles':len(atlas.tiles),
            'pans_after_initial':len(pans)-1,'pans_at_zero_true_speed':stopped_pans,'steady_pan_intervals':len(steady),
            'steady_pan_p10_median_p90_s':[metric(steady,q) for q in (10,50,90)],
            'filter_p95_along_track_error_m':metric(along,95),'filter_p95_position_error_m':metric(position,95),
            'nearest_p95_position_error_m':metric(baseline,95),'filter_fixes_outside_reference_edges':off,
            'nearest_fixes_outside_reference_edges':nearest,'max_search_visits_per_fix':int(max(r['visits'] for r in rows)),
            'gaps':[{'first_missing_s':a,'first_return_s':b,'correct_reference_within_25m_after_return_s':c} for a,b,c in gap_runs]}


def frames(renderer,rows,runner,work,reverse):
    images=[];plane=W*H//8;raw=work/'page.raw'
    for (cx,cy,mpp),group in itertools.groupby(rows,key=lambda r:(r['cx'],r['cy'],r['mpp'])):
        im,_=renderer.page(cx,cy,mpp,reverse=reverse);raw.write_bytes(im.tobytes('raw','1;I'))
        group=list(group);cmd=''.join(f"{round(W/2+(r['x']-cx)/mpp)} {round(MH/2-(r['y']-cy)/mpp)} {int(r['heading'])} {int(r['state']!=0)}\n" for r in group)
        blob=subprocess.run([runner,'ink',raw],input=cmd.encode(),capture_output=True,check=True).stdout
        if len(blob)!=len(group)*plane:raise ValueError('incomplete compositor output')
        images.extend(Image.frombytes('1',(W,H),blob[i:i+plane],'raw','1;I') for i in range(0,len(blob),plane))
    return images


def reference_gpx(path,atlas,trip,reverse):
    root=ET.Element('gpx',version='1.1',creator='Field Atlas',xmlns='http://www.topografix.com/GPX/1/1')
    meta=ET.SubElement(root,'metadata');ET.SubElement(meta,'desc').text='Mapped reference path for the simulated rail trip. '+atlas.meta['credits'][0]
    tr=ET.SubElement(root,'trk');ET.SubElement(tr,'name').text=('Chur – Zürich HB' if reverse else 'Zürich HB – Chur')+' (reference)'
    seg=ET.SubElement(tr,'trkseg');lon,lat=atlas.meta['origin_lon_lat'];mx,my=atlas.meta['metres_per_degree']
    for x,y in trip.points:ET.SubElement(seg,'trkpt',lat=f'{lat+y/my:.7f}',lon=f'{lon+x/mx:.7f}')
    ET.indent(root);ET.ElementTree(root).write(path,encoding='utf-8',xml_declaration=True)


def run(args):
    atlas=Atlas(args.pack);trip=Trip(atlas,args.reverse);out=args.output;work=args.work
    out.mkdir(parents=True,exist_ok=True);work.mkdir(parents=True,exist_ok=True)
    truth=simulate(work,atlas,trip)
    cmd=[args.runner,'replay',args.pack,work/'gnss.csv','10']
    if args.itinerary:cmd.append('--itinerary')
    with (work/'poses.csv').open('w') as f:subprocess.run(cmd,stdout=f,check=True)
    with (work/'poses.csv').open() as f:rows=[{k:float(v) for k,v in r.items()} for r in csv.DictReader(f)]
    lon,lat=atlas.meta['origin_lon_lat'];mx,my=atlas.meta['metres_per_degree']
    with (work/'gnss.csv').open() as f:fix_xy={int(r['t']):((float(r['lon'])-lon)*mx,(float(r['lat'])-lat)*my) for r in csv.DictReader(f)}
    stats=report(atlas,trip,truth,rows,fix_xy);stats['declared_itinerary']=args.itinerary
    (out/'replay.json').write_text(json.dumps(stats,indent=2,ensure_ascii=False)+'\n');print(json.dumps(stats,indent=2))
    if args.stats_only:return
    renderer=Renderer(atlas);xs,ys=zip(*trip.points);zoom=max((max(xs)-min(xs))/(W-160),(max(ys)-min(ys))/(MH-90))
    overview,_=renderer.page((min(xs)+max(xs))/2,(min(ys)+max(ys))/2,zoom,overview=True,reverse=args.reverse)
    overview.save(out/'overview.png')
    # Murg on the south shore of Walensee: choose the window by chainage so both directions work.
    x,y=next((x,y) for x,y,k,_,name in atlas.labels if k==0 and name=='Murg')
    s=trip.chainage(x,y,range(len(trip.edges)));t=min(range(len(truth)),key=lambda t:abs(truth[t][0]-s))
    start=max(0,(t-18)*10);clip=rows[start:start+360:2]
    ims=frames(renderer,clip,args.runner,work,args.reverse)
    ims[len(ims)//2].save(out/'walensee.png')
    ims[0].save(out/'walensee.gif',save_all=True,append_images=ims[1:],duration=200,loop=0,disposal=1)
    gap=max(stats['gaps'],key=lambda g:g['first_return_s']-g['first_missing_s']);mid=(gap['first_missing_s']+gap['first_return_s'])//2
    frames(renderer,[rows[mid*10]],args.runner,work,args.reverse)[0].save(out/'tunnel.png')
    reference_gpx(out/'reference.gpx',atlas,trip,args.reverse)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('pack',type=Path);p.add_argument('--runner',required=True,type=Path)
    p.add_argument('--work',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--reverse',action='store_true')
    p.add_argument('--itinerary',action='store_true',help='give the matcher the planned line, as on the badge')
    p.add_argument('--stats-only',action='store_true',help='write replay.json without rendering images')
    run(p.parse_args())
