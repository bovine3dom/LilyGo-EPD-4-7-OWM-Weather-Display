#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Test RLT1 packing, clipping, topology, raster bit order, density budgets and page faults."""
import argparse
import json
from pathlib import Path
import random
import struct
import tempfile
from zlib import crc32
from check_rail_tiles import EDGE,hit,run
from rail_spool import sha,extract
from rail_tile_pack import build

KEY='bc'*32
def synthetic(encode,probe,d):
    # The origin lies exactly on a detail-tile and all four overview pixel boundaries.
    x=-18000000+4384*4096;y=-9000000+3488*4096
    edges=[
        (1,2,-9000,0,0,0,0),(2,3,0,0,9000,0,0), # one east-west physical track
        (4,5,0,-9000,0,0,16),(5,6,0,0,0,9000,16), # bridge: a different node at the crossing
        (7,8,0,0,0,0,32),(9,10,-8192,8192,8192,-8192,8),(11,12,-12000,3000,12000,3001,1),
        (23,24,8000,-7000,8400,-6800,4),(25,26,-6300,-6300,-6400,-6400,2),
        (2**39,2**39+4,-1,-1,0,0,3)]
    rng=random.Random(384117)
    for i in range(300):
        edges.append((1000+2*i,1001+2*i,*[rng.randint(-10600,10600) for _ in range(4)],rng.choice([0,8,16,32,1,2,3,4])))
    edges=[(i,j,x+a,y+b,x+c,y+f,z) for i,j,a,b,c,f,z in edges]
    bounds=[x-10000,y-10000,x+10000,y+10000];allrows=set(edges);spool=d/'spool';spool.mkdir();raw=spool/'edges.bin'
    with raw.open('wb') as f:
        for e in edges+[edges[0]]*4:f.write(EDGE.pack(*e))
    (spool/'spool.json').write_text(json.dumps(dict(format='osm-rail-spool-v1',source_url='urn:test',source_timestamp='',
        source_sha256=KEY,rail_input_sha256='ad'*32,bbox_e5=bounds,pairs=len(edges)+4,sha256=sha(raw),counts={},attribution='fixture')))
    card=d/'rail.rlt';small=build(spool,card,encode,13)
    assert small['sort_files']>32 and small['detail_rows']<small['tile_postings_before_dedup']
    assert build(spool,d/'large.rlt',encode,10000)['sha256']==small['sha256']
    def query(b,mode='detail',lim=50000,card=card,key=KEY):return run(probe,card,key,b,mode,lim)
    def clipped(b):return max(b[0],bounds[0]),max(b[1],bounds[1]),min(b[2],bounds[2]),min(b[3],bounds[3])
    windows=[bounds,[x,y,x,y],[x,y-4096,x,y+4096],[x-4096,y,x+4096,y],
             [x-16000,y-16000,x-4000,y-4000],[x-10000,y-10000,x-10000,y-10000]]
    for _ in range(100):
        a,b,c,f=[rng.randint(-13000,13000) for _ in range(4)]
        windows.append([x+min(a,c),y+min(b,f),x+max(a,c),y+max(b,f)])
    for w in windows:
        actual=query(w);rect=clipped(w)
        if rect[0]>rect[2] or rect[1]>rect[3]:assert actual['status']=='outside' and not actual['rows'];continue
        want={r for r in allrows if hit(rect,r)};got=list(map(tuple,actual['rows']))
        assert actual['status']=='ok' and set(got)==want and len(got)==len(want),(w,want-set(got),set(got)-want)
        assert actual['clipped']==(tuple(w)!=rect)
    hitcross=query([x,y,x,y])['rows']
    assert {(a,b) for a,b,*_ in hitcross} >= {(1,2),(2,3),(4,5),(5,6),(7,8),(2**39,2**39+4)}
    for mode in ('detail','overview0','overview1','overview2','overview3'):
        a=query(bounds,mode,0);assert a['status']=='too wide' and a['emitted']==0
    assert query([x+20000,y,x+20200,y+1])['status']=='outside'
    assert query([x+300,y,x,y])['status']=='invalid'
    # Decode the south-row-first masks independently. Each coarser bit equals the OR of 4 x 4 child bits.
    prev=None
    for lv in range(4):
        r=query(bounds,f'overview{lv}');bits=set();unit=256*4**lv
        for w,s,side,h in r['rows']:
            assert side==32*unit
            data=bytes.fromhex(h);u=(w+18000000)//unit;v=(s+9000000)//unit
            for j in range(32):
                for i in range(32):
                    if data[4*j+i//8] & (1<<(i%8)):bits.add((u+i,v+j))
        if prev is None:
            for _,_,x1,y1,x2,y2,f in edges:
                if f&7>1:continue
                for a,b in ((x1,y1),(x2,y2)):
                    if bounds[0]<=a<=bounds[2] and bounds[1]<=b<=bounds[3]:assert ((a+18000000)//unit,(b+9000000)//unit) in bits
        else:assert bits=={(i//4,j//4) for i,j in prev}
        prev=bits
    detail=query(bounds,'auto');assert detail['status']=='ok' and detail['level']==-1 and len(detail['rows'])==len(query(bounds)['rows'])
    auto=query(bounds,'auto',0);assert auto['status']=='ok' and auto['level']==0 and auto['rows']==query(bounds,'overview0')['rows']
    assert query(bounds,key='00'*32)['status']=='invalid'
    blob=card.read_bytes()
    for pos in (0,4092,4100,struct.unpack_from('<I',blob,76)[0]*4096+13):
        damaged=d/f'fault-{pos}';b=bytearray(blob);b[pos]^=64;damaged.write_bytes(b);assert query(bounds,card=damaged)['status']=='invalid'
    truncated=d/'short';truncated.write_bytes(blob[:-1]);assert query(bounds,card=truncated)['status']=='invalid'
    # A valid checksum with an invalid detail record must still fail closed.
    bad=d/'bad-row';b=bytearray(blob);page=struct.unpack_from('<I',b,76)[0]*4096;b[page+12+23]=255
    struct.pack_into('<I',b,page+4092,crc32(b[page:page+4092],struct.unpack_from('<I',b,4092)[0]));bad.write_bytes(b)
    assert query(bounds,card=bad)['status']=='invalid'
    empty=d/'empty.rlt';eb=(bounds[0],bounds[1],bounds[0]+1,bounds[1]+1);z=build(spool,empty,encode,32,eb)
    assert z['detail_rows']==0 and query(eb,card=empty)['status']=='ok'
    return dict(viewports=len(windows),levels=4,reader_bytes=query(bounds)['reader_bytes'],identical_sort_output=small['sha256'])

def osm_test(encode,probe,d):
    # The first way spans two real OSM nodes at the same coordinate as another railway at an overpass.
    xml=d/'example.osm';xml.write_text("""<osm version="0.6" generator="test">
<node id="10" lat="50" lon="-1.01"/><node id="11" lat="50" lon="-1"/><node id="12" lat="50" lon="-0.99"/>
<node id="13" lat="49.99" lon="-1"/><node id="14" lat="50" lon="-1"/><node id="15" lat="50.01" lon="-1"/>
<way id="21"><nd ref="12"/><nd ref="11"/><nd ref="10"/><tag k="railway" v="rail"/></way>
<way id="22"><nd ref="13"/><nd ref="14"/><nd ref="15"/><tag k="railway" v="subway"/><tag k="tunnel" v="yes"/></way>
<way id="23"><nd ref="10"/><nd ref="14"/><tag k="railway" v="rail"/><tag k="service" v="siding"/></way>
<way id="24"><nd ref="11"/><nd ref="12"/><tag k="railway" v="construction"/></way></osm>""")
    b=(-102000,4998000,-98000,5002000);p=d/'osm-spool';m=extract(xml,xml,'urn:fixture',b,p);assert m['by_type']=={'rail':2,'subway':2}
    assert m['counts']['tunnel_or_covered_pairs']==2
    card=d/'from-osm.rlt';build(p,card,encode,3)
    r=run(probe,card,sha(xml),b)
    assert sorted((a,b,f) for a,b,*_,f in r['rows'])==[(10,11,0),(11,12,0),(13,14,12),(14,15,12)]
    broken=d/'missing.osm';broken.write_text(xml.read_text().replace('<nd ref="11"/><nd ref="10"/>','<nd ref="999"/><nd ref="10"/>'))
    try:extract(broken,broken,'urn:fixture',b,d/'invalid')
    except ValueError as ex:assert '999' in str(ex)
    else:raise AssertionError('Expected missing OSM node to stop build')
    assert not (d/'invalid').exists()
    return m['by_type']
if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('encoder',type=Path);a.add_argument('probe',type=Path)
    a.add_argument('--pyosmium',action='store_true');args=a.parse_args()
    with tempfile.TemporaryDirectory() as name:
        d=Path(name);res=synthetic(args.encoder.resolve(),args.probe.resolve(),d)
        if args.pyosmium:res['osm_way_policy']=osm_test(args.encoder.resolve(),args.probe.resolve(),d)
        print(json.dumps(res,indent=2))
