#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Try an optional station hint on the installed field data. Reads only, works offline."""
import argparse
from collections import defaultdict
from dataclasses import dataclass
import json
from math import hypot, inf
from pathlib import Path
import struct
import unicodedata
import zlib

APP=Path(__file__).resolve().parents[2]/'firmware/atlas_pro'
# Search behaviour follows Oliver Blanthorn's departures/index.html:getStations. See DEPARTURES-LICENSE.
LATIN=str.maketrans({'æ':'ae','Æ':'AE','œ':'oe','Œ':'OE','ø':'o','Ø':'O','ß':'ss','ł':'l','Ł':'L','đ':'d','Đ':'D',
                     'ð':'d','Ð':'D','þ':'th','Þ':'Th','ħ':'h','Ħ':'H','ı':'i','ŧ':'t','Ŧ':'T','ſ':'s'})
def plain(s):return ''.join(c for c in unicodedata.normalize('NFD',s.translate(LATIN)) if not unicodedata.combining(c))
def punctuation(c):return unicodedata.category(c).startswith('P')
def accepts(query,name):
    if query==query.lower():name=name.lower()
    if plain(query)==query:name=plain(name)
    if any(map(punctuation,query)):return query in name
    return any(query in ''.join(replace if punctuation(c) else c for c in name) for replace in ('',' '))

@dataclass(frozen=True)
class Station:
    id:int; name:str; points:tuple

def stations(book,places):
    b=book.read_bytes();p=places.read_bytes();raw=zlib.decompress(b[8:]);tag,off,count=struct.unpack_from('<4sII',raw,len(raw)-12)
    if b[:4]!=b'ZLB1' or len(raw)!=int.from_bytes(b[4:8],'little') or tag!=b'STN1' or off+36*count+12!=len(raw):raise ValueError('Station names')
    magic,n,aliases,crc=struct.unpack_from('<4sHHI',p)
    if magic!=b'PLS1' or 12+14*n+8*aliases!=len(p) or zlib.crc32(p[12:])!=crc:raise ValueError('Station places')
    names={i:s.partition(b'\0')[0].decode('latin1') for i,s in struct.iter_unpack('<I32s',raw[off:-12])};points=defaultdict(list)
    for x,y,i,_ in struct.iter_unpack('<iiIH',p[12:12+14*n]):points[i].append((x,y))
    return {i:Station(i,names[i],tuple(pts)) for i,pts in points.items()}

def ranks(file):
    if not file:return {}
    groups=defaultdict(dict)
    for row in json.loads(file.read_text()):
        name,sep,country=row['name'].rpartition(', ')
        if sep:
            g=groups[plain(name.lower())];g[country]=max(g.get(country,0),row['longest_route_km'] or 0)
    # A name alone cannot link two stations of the same name across a border. Give these no imported rank.
    return {k:next(iter(v.values())) for k,v in groups.items() if len(v)==1}

def search(index,query,weights=None,near=None,limit=8):
    q=query.strip();weights=weights or {};rows=[]
    for s in index.values():
        if (not q and near is None) or (q and not accepts(q,s.name)):continue
        km=weights.get(plain(s.name.lower()),0)
        distance=min((hypot(x-u,y-v) for x,y in s.points for u,v in near.points),default=inf)/1000 if near else inf
        key=(-km,distance,s.name,s.id) if q else (distance,-km,s.name,s.id)
        rows.append((key,s))
    return [s for _,s in sorted(rows)[:limit]]

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('query',nargs='?',default='')
    p.add_argument('--near',type=int,metavar='STATION_ID',help='show nearby stations with an empty query')
    p.add_argument('--ranks',type=Path,help='departures/make_station_list/friendly_stations_with_distance.json')
    p.add_argument('--book',type=Path,default=APP/'travel.bin');p.add_argument('--places',type=Path,default=APP/'places.bin')
    a=p.parse_args();index=stations(a.book,a.places)
    if a.near is not None and a.near not in index:p.error('Unknown station ID in this field pack')
    if not a.query.strip() and a.near is None:p.error('Supply a station name or a nearby station ID')
    for s in search(index,a.query,ranks(a.ranks),index.get(a.near)):print(s.id,s.name,sep='\t')

if __name__=='__main__':main()
