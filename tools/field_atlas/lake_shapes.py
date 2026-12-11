#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Keep closed Swiss shore and island rings for stipple and lake names at any bearing."""
import argparse
import struct
from pathlib import Path
import osmium
from field_water import area,simplify
from corridor import xy
from national import display

REC=struct.Struct('<iiiiIBBH');HEAD=struct.Struct('<4sII');PAIR=struct.Struct('<HH')

def record(q,text,flags):
    x,y=map(min,zip(*q));xx,yy=map(max,zip(*q))
    if len(q)<4 or q[0]!=q[-1] or max(xx-x,yy-y)>65535 or len(text)>38:raise ValueError('Lake ring extent, closure or label')
    # Long water bodies need an anchor that stays in the visible part.
    anchors=[]
    if text:
        for frac in (.5,.25,.75,.1,.9):
            t=round(y+(yy-y)*frac)+.5;cross=sorted(a+(t-b)*(c-a)/(d-b) for (a,b),(c,d) in zip(q,q[1:]) if (b>t)!=(d>t))
            for a,b in sorted(zip(cross[::2],cross[1::2]),key=lambda v:v[0]-v[1])[:1]:anchors.append((round((a+b)/2),round(t)))
    points=b''.join(PAIR.pack(u-x,v-y) for u,v in anchors+q)
    return REC.pack(4*x,4*y,4*xx,4*yy,len(q),len(text),flags,len(anchors))+text+points

def build(src,out):
    rows=[];seen=set()
    for o in osmium.FileProcessor(src).with_locations('sparse_mem_array').with_areas().with_filter(osmium.filter.EntityFilter(osmium.osm.AREA)):
        k=o.tags.get('water')
        if o.tags.get('waterway')=='riverbank' or not (k in ('lake','reservoir') or k is None and o.tags.get('natural')=='water'):continue
        for outer in o.outer_rings():
            pts=[xy(n.lon,n.lat) for n in outer];m=area(pts)
            if m<50000:continue
            name=display(o.tags.get('name') or '')
            for i,ring in enumerate([pts]+[[xy(n.lon,n.lat) for n in h] for h in o.inner_rings(outer)]):
                if i and area(ring)<2500:continue
                q=[(round(x/4),round(y/4)) for x,y in simplify(ring,8)];key=tuple(sorted(q[:-1]))
                if len(q)<4 or q[0]!=q[-1] or key in seen:continue
                seen.add(key);flags=int(m>=4e6)*2+int(bool(i))
                rows.append((-m,record(q,b'' if i else name,flags)))
    body=b''.join(row for _,row in sorted(rows));out.write_bytes(HEAD.pack(b'LAK1',len(rows),12+len(body))+body);print(len(rows),'rings;',out.stat().st_size,'bytes')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('source',type=Path);p.add_argument('output',type=Path);a=p.parse_args();build(a.source,a.output)
