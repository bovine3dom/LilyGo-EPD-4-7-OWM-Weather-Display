#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Pack 32 m shade cells for close views along the field railways."""
import argparse
from collections import defaultdict
from pathlib import Path
import struct
import zlib
import build
import corridor as c
from pack import Atlas,TIDX,decode_tile


def make(cache,atlas,journey,out,budget=278000):
    at=Atlas(atlas);rows={t:zlib.compress(at.terrain(t),9) for t in at.tiles};used=16+sum(16+len(v) for v in rows.values());first=used
    b=zlib.decompress(journey.read_bytes()[8:]);stations=set()
    for i in range(struct.unpack_from('<H',b,4)[0]):
        off,n=struct.unpack_from('<II',b,8+68*i+48)
        for x,y,_ in struct.iter_unpack('<iif',b[off:off+12*n]):stations.add((x//2048,y//2048))
    targets={}
    for x,y in stations:
        for dx in range(-2,3):
            for dy in range(-2,3):
                k=x+dx,y+dy;targets[k]=min(targets.get(k,10),dx*dx+dy*dy)
    blocks=defaultdict(list)
    for k in targets:
        x,y=k;sw=c.lonlat(x*2048-128,y*2048-128);ne=c.lonlat((x+1)*2048+128,(y+1)*2048+128)
        if k not in rows and sw[0]>8 and sw[1]>46 and ne[0]<10 and ne[1]<48:blocks[x//8,y//8].append(k)
    more={}
    for sub in blocks.values():
        idx,data=build.relief(cache,sub)
        for x,y,off,n,codec in TIDX.iter_unpack(idx):more[x,y]=zlib.compress(decode_tile(codec,data[off:off+n]),9)
    for k in sorted(more,key=lambda k:(targets[k],k)):
        v=more[k];size=16+len(v)
        if used+size<=budget:used+=size;rows[k]=v
    idx=bytearray();payload=bytearray();offset=16+16*len(rows)
    for (x,y),src in sorted(rows.items()):idx+=struct.pack('<hhIII',x,y,offset+len(payload),len(src),zlib.crc32(src));payload+=src
    out.write_bytes(struct.pack('<4sIII',b'HAT1',len(rows),used,zlib.crc32(idx))+idx+payload)
    assert used==out.stat().st_size<=budget
    print(len(at.tiles),'original detail tiles;',first,'bytes;',len(rows),'total tiles;',used,'bytes')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for key in ('cache','atlas','journey','output'):p.add_argument(key,type=Path)
    a=p.parse_args();make(a.cache,a.atlas,a.journey,a.output)
