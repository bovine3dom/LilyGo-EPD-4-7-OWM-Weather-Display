#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Check selected OSM outlines and the label order in a rebuilt field atlas."""
from pathlib import Path
import struct
import sys
import tempfile
import zipfile
import zlib

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools/field_atlas'))
import national as nat
from field_water import HEADER,CHUNK,encode,rivers_joined,simplify


def unpack(b):
    n,=struct.unpack_from('<I',b);raw=zlib.decompress(b[4:]);assert n==len(raw);return raw

def test_names():
    with tempfile.TemporaryDirectory() as d:
        f=Path(d)/'CH.zip';rows=[]
        # Same coordinates and same old four-kilometre cell. Compare heights in metres,
        # including a tie, sea level, a negative spot height, and an unknown elevation.
        for name,kind,z in [('Alpha','PK','1210'),('Bravo','MT','1211'),('Zero','HLL','0'),('Low','HLL','-2'),
                            ('Unknown','HLLS',''),('Summits','PKS','1210'),('Ridge group','MTS','1100')]:
            v=['']*19;v[1]=name;v[4:8]=['46.3','8.6','T',kind];v[15]=z;rows.append('\t'.join(v))
        with zipfile.ZipFile(f,'w') as stream:stream.writestr('CH.txt','\n'.join(rows)+'\n')
        b,count=nat.label_blob(nat.labels([(0,0,1,160,'Town')],f));raw=unpack(b);i=0;names=[]
        while i<len(raw):
            _,_,_,_,n,_=struct.unpack_from('<iiBBBB',raw,i);names.append(raw[i+12:i+12+n].decode());i+=12+n
        assert count==8 and names==['Town','Bravo 1211 m','Alpha 1210 m','Summits 1210 m','Ridge group 1100 m','Zero 0 m','Low -2 m','Unknown']

def check_lines():
    # Preserve a bend and the enclosed island; a branch keeps separate river paths.
    assert simplify([(0,0),(10,0),(20,0),(20,30)],2)==[(0,0),(20,0),(20,30)]
    a,b,c,d,e=(0,0),(20,20),(40,20),(60,20),(40,40)
    merged=list(rivers_joined([[a,b],[c,b],[c,d],[e,c]]));assert len(merged)==3 and sum(len(q)-1 for q in merged)==4
    buf,counts,chunks,points=encode([(0,[(0,0),(100,0),(100,100),(0,100),(0,0)]),(3,[(-20,-20),(8,12)])],2)
    assert counts=={0:1,3:1} and chunks==2 and points==7 and CHUNK.unpack_from(buf)[-1]==0
    path=ROOT/'firmware/atlas_pro/scenic.bin';raw=unpack(path.read_bytes());magic,chunks,n=HEADER.unpack_from(raw)
    assert magic==b'LNS1' and n==len(raw)-12;pos=12;kinds=set();segs=0
    for _ in range(chunks):
        x,y,w,h,length,points,kind=CHUNK.unpack_from(raw,pos);pos+=16;end=pos+length;u=v=0
        def delta():
            nonlocal pos
            result=0
            for shift in range(0,21,7):
                assert pos<end;b=raw[pos];pos+=1;result|=(b&127)<<shift
                if b<128:return result//2 if not result&1 else -1-result//2
            raise ValueError('bad delta')
        assert 2<=points<=48
        for _ in range(points):u+=delta();v+=delta();assert 0<=u<=w and 0<=v<=h
        assert pos==end;kinds.add(kind);segs+=points-1
    assert pos==len(raw) and kinds=={0,1,2,3} and segs>50000

if __name__=='__main__':
    test_names();check_lines();print('Town and summit ordering, missing heights, water chains, contour windows and all line bounds OK.')
