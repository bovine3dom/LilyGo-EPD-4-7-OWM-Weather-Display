#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Index GeoNames on the build host. Keep all active settlements and named hills in the close layer."""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
import sqlite3
import unicodedata
from zipfile import ZipFile
from mapterhorn_grid import LAT0,LON0,MX,MY,EUROPE

MACRO=262144
PEAKS={b'PK',b'PKS',b'MT',b'MTS',b'HLL',b'HLLS'}
WATER={b'LK',b'LKS',b'RSV',b'LKN',b'FJD',b'BAY',b'GULF',b'STRT',b'SEA'}
def text(name,fallback):
    supported='ÄÖÜäöüéè';s=name.strip()
    if any(c not in supported and c.isalpha() and not unicodedata.normalize('NFKD',c).encode('ascii','ignore') for c in s):s=fallback or s
    s=s.translate(str.maketrans({'ø':'o','Ø':'O','æ':'ae','Æ':'AE','œ':'oe','Œ':'OE','ß':'ss','Ł':'L','ł':'l','ð':'d','Đ':'D','þ':'th'}))
    return ''.join(c if ' '<=c<='~' or c in supported else unicodedata.normalize('NFKD',c).encode('ascii','ignore').decode() for c in s).strip().encode('latin1')[:38]

def row(f,bounds):
    k,c=f[6],f[7]
    if k==b'P' and c not in (b'PPLH',b'PPLQ',b'PPLW'):kind=1
    elif k==b'T' and c in PEAKS:kind=2
    elif k==b'S' and c in (b'RSTN',b'RSTP'):kind=0
    elif k==b'H' and c in WATER:kind=3
    else:return
    lon,lat=float(f[5]),float(f[4]);w,s,e,n=bounds
    if not (w<=lon<e and s<=lat<n):return
    name=text(f[1].decode(),f[2].decode());pop=int(f[14] or 0);height=int(f[15]) if f[15] else None
    if not name:return
    x=round((lon-LON0)*MX);y=round((lat-LAT0)*MY)
    if kind==1:
        rank=min(250,round(75+27*math.log10(max(1,pop))));rank=max(rank,{b'PPLC':245,b'PPLA':213,b'PPLA2':177}.get(c,0));score=rank
    elif kind==2:
        rank=0;score=height if height is not None else int(f[16] or -32768)
        if height is not None:
            suffix=f' {height} m'.encode();name=name[:38-len(suffix)].rstrip()+suffix
    elif kind==3:rank=200;score=2 if c in (b'SEA',b'GULF') else 1
    else:rank=181;score=rank
    return (x//MACRO,y//MACRO,x,y,kind,rank,max(-32768,min(32767,score)),name)

def build(src,dst,bounds=EUROPE):
    tmp=dst.with_suffix('.tmp');tmp.unlink(missing_ok=True);counts=Counter()
    with sqlite3.connect(tmp) as db,ZipFile(src) as z,z.open('allCountries.txt') as fd:
        db.execute('pragma journal_mode=off');db.execute('pragma synchronous=off');db.execute('create table names(mx,my,x,y,k,r,s,name blob)');batch=[]
        for line in fd:
            f=line.rstrip(b'\r\n').split(b'\t');v=row(f,bounds)
            if v:
                counts[v[4]]+=1;batch.append(v)
                if len(batch)==8192:db.executemany('insert into names values(?,?,?,?,?,?,?,?)',batch);batch.clear()
        db.executemany('insert into names values(?,?,?,?,?,?,?,?)',batch);db.execute('create index tile on names(mx,my)')
    tmp.replace(dst)
    with src.open('rb') as f:sha=hashlib.file_digest(f,'sha256').hexdigest()
    return dict(source='https://download.geonames.org/export/dump/allCountries.zip',sha256=sha,license='GeoNames CC BY 4.0',bounds=bounds,counts=dict(counts))

if __name__=='__main__':
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('source',type=Path);a.add_argument('index',type=Path);args=a.parse_args();print(json.dumps(build(args.source,args.index)))
