#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Plan or fetch bounded ranges of Mapterhorn's public planet. The badge and card are outside this tool."""
import argparse
from functools import lru_cache
import hashlib
import json
from pathlib import Path
import re
import time
from urllib.request import build_opener, ProxyHandler, Request
from pmtiles.tile import deserialize_header, deserialize_directory, find_tile, zxy_to_tileid, TileType, Compression
from mapterhorn_grid import source_box, EUROPE

BASE='https://download.mapterhorn.com/'
URL=BASE+'planet.pmtiles'
LIMIT=4<<20
sha=lambda b:hashlib.sha256(b).hexdigest()


def publish(path,b):
    tmp=path.with_suffix(path.suffix+'.part');tmp.write_bytes(b);tmp.replace(path)


def jsonbytes(v):return (json.dumps(v,sort_keys=True,separators=(',',':'))+'\n').encode()


class Source:
    def __init__(self):self.direct=build_opener(ProxyHandler({}));self.tag=None;self.size=0;self.received=0
    def get(self,at,n):
        if not 0<n<=LIMIT or at<0 or (self.size and at+n>self.size):raise ValueError('Invalid source span')
        hdr={'Range':f'bytes={at}-{at+n-1}','Accept-Encoding':'identity','User-Agent':'FieldAtlas-Mapterhorn/1.0'}
        if self.tag:hdr['If-Match']=self.tag
        for i in range(3):
            try:
                with self.direct.open(Request(URL,headers=hdr),timeout=30) as f:
                    cr=f.headers.get('Content-Range','');tag=f.headers.get('ETag','');m=re.fullmatch(r'bytes (\d+)-(\d+)/(\d+)',cr)
                    if (f.status!=206 or not m or tuple(map(int,m.groups()[:2]))!=(at,at+n-1) or
                        not tag.startswith('"') or not tag.endswith('"') or (self.tag and (self.tag!=tag or int(m[3])!=self.size))):
                        raise ValueError('Refused a whole-object response or a changed source')
                    buf=f.read(n+1)
                    if len(buf)!=n:raise OSError('Incomplete range')
                    self.tag=tag;self.size=int(m[3]);self.received+=n;return buf
            except OSError:
                if i==2:raise
                time.sleep(1+i)
    def small(self,name,limit):
        with self.direct.open(Request(BASE+name,headers={'User-Agent':'FieldAtlas-Mapterhorn/1.0','Accept':'application/json'}),timeout=20) as f:b=f.read(limit+1)
        if len(b)>limit:raise ValueError('Source metadata size')
        return b


def ranges(pairs):
    """Deduplicate repeated content, then coalesce adjacent ranges. Bounds keep each HTTP read small."""
    group=[];start=end=0
    for a,n in sorted(set(pairs)):
        if n>LIMIT:raise ValueError('Oversize WebP')
        if group and (a<end or a-end>4096 or a+n-start>LIMIT):yield start,end,group;group=[]
        if not group:start=a
        end=a+n;group.append((a,n))
    if group:yield start,end,group


def run(dest,bbox,zoom,fetch,budget,pin=None):
    dest.mkdir(parents=True,exist_ok=True);s=Source();h=deserialize_header(s.get(0,127));box=source_box(bbox,zoom)
    if h['internal_compression']!=Compression.GZIP or h['tile_type']!=TileType.WEBP or h['tile_compression']!=Compression.NONE or not h['min_zoom']<=zoom<=h['max_zoom']:raise ValueError('Unexpected PMTiles edition')
    info=json.loads(s.small('download_urls.json',512000));record=next(t for t in info['items'] if t['url']==URL)
    if record['size']!=s.size:raise ValueError('Catalogue and PMTiles differ')
    credits=s.small('attribution.json',1000000);rows=json.loads(credits)
    if not rows or not all('license' in r and 'producer' in r for r in rows):raise ValueError('Missing source credits')
    identity=dict(url=URL,etag=s.tag,bytes=s.size,version=info['version'],catalogue_md5=record['md5sum'],credits_sha256=sha(credits),bbox=list(bbox),zoom=zoom,source_box=box)
    if pin and any(identity[k]!=pin[k] for k in ('url','etag','bytes','version','catalogue_md5','credits_sha256')):
        raise ValueError('The archive or its credits differ from the selected edition')
    ident=sha(jsonbytes(identity));manifest=dest/'source.json';selection=dest/'selection.json'
    if selection.exists() and selection.read_bytes()!=jsonbytes(identity):raise ValueError('Use a new directory for the changed edition/area')
    publish(selection,jsonbytes(identity));publish(dest/'attribution.json',credits)
    @lru_cache(maxsize=32)
    def directory(at,n):
        if s.received+n>8<<20:raise ValueError('Directory read budget')
        return deserialize_directory(s.get(at,n))
    def locate(i):
        at,n=h['root_offset'],h['root_length']
        for _ in range(4):
            ent=find_tile(directory(at,n),i)
            if ent is None:return None
            if ent.run_length:
                if ent.length<=0 or ent.offset+ent.length>h['tile_data_length']:raise ValueError('Tile span')
                return h['tile_data_offset']+ent.offset,ent.length
            if ent.offset+ent.length>h['leaf_directory_length']:raise ValueError('Leaf span')
            at,n=h['leaf_directory_offset']+ent.offset,ent.length
        raise ValueError('PMTiles directory depth')
    w,n,e,b=box
    if (e-w+1)*(b-n+1)>40000:raise ValueError('Split this detail layer into smaller regions')
    spans={f'{x},{y}':locate(zxy_to_tileid(zoom,x,y)) for y in range(n,b+1) for x in range(w,e+1)}
    pairs=set(x for x in spans.values() if x);groups=list(ranges(pairs));amount=sum(z-a for a,z,_ in groups)
    summary=dict(zoom=zoom,source_tiles=len(spans),archive_absences=sum(v is None for v in spans.values()),unique_payloads=len(pairs),range_bytes=amount,directory_bytes=s.received,requests=len(groups),edition=info['version'])
    print(json.dumps(summary),flush=True)
    if not fetch:return
    if budget<=0 or amount+s.received>budget*(1<<20):raise ValueError('Budget too small; tile transfer stayed off')
    cache=dest/'tiles';cache.mkdir(exist_ok=True);journal=dest/'checked.jsonl';checked={}
    if journal.exists():
        for line in journal.read_bytes().splitlines():
            try:a,n,d=json.loads(line);path=cache/(d+'.webp')
            except (ValueError,TypeError):continue
            if re.fullmatch('[a-f0-9]{64}',d) and (a,n) in pairs and path.is_file() and sha(path.read_bytes())==d:checked[a,n]=d
    with journal.open('ab') as log:
        log.write(b'\n')
        for a,end,items in ranges(pairs-checked.keys()):
            chunk=s.get(a,end-a)
            for i,n in items:
                buf=chunk[i-a:i-a+n]
                if buf[:4]!=b'RIFF' or buf[8:12]!=b'WEBP':raise ValueError('Expected WebP')
                d=sha(buf);publish(cache/(d+'.webp'),buf);checked[i,n]=d;log.write(jsonbytes([i,n,d]))
            log.flush()
    publish(manifest,jsonbytes(dict(identity=identity,id=ident,tiles={k:checked[v] if v else None for k,v in spans.items()})))
    print(f'Complete local source: {manifest}; {s.received:,} range bytes this run.',flush=True)

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('directory',type=Path);p.add_argument('--bbox',nargs=4,type=float,default=EUROPE);p.add_argument('--zoom',type=int,default=8)
    p.add_argument('--fetch',action='store_true',help='fetch selected WebP ranges on this computer');p.add_argument('--max-mib',type=int,default=0)
    a=p.parse_args();run(a.directory,a.bbox,a.zoom,a.fetch,a.max_mib)
