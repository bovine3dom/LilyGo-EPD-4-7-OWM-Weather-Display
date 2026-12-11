# SPDX-License-Identifier: GPL-3.0-only
"""Compare every published run, station, time and service day with the host extract."""
from collections import Counter
import json
from pathlib import Path
import struct
import sys
import zlib

def check(edition, older, year):
    raw=Path(edition).read_bytes()
    magic,crc,_,_,_,nd,ns,nr,nc,nz,ncal,zone,version=struct.unpack_from('<4sIIIQ6HBB',raw)
    assert (magic,zone,version)==(b'RDT2',1,1) and crc==zlib.crc32(raw[8:])
    width=(nd+7)//8;at=38+nd*8
    masks=[int.from_bytes(raw[at+j*(width+12):at+j*(width+12)+width],'little') for j in range(ncal)]
    at+=ncal*(width+12);ids=[struct.unpack_from('<I',raw,at+18*k)[0] for k in range(ns)]
    at+=18*ns;pat=at+13*nr;st=pat+6*nc;assert st+nz==len(raw)
    def txt(i):return raw[st+i:raw.index(b'\0',st+i)].decode('latin1')
    def include(tally,key,mask):
        while mask:
            bit=mask&-mask;tally[(key,bit.bit_length()-1)]+=1;mask-=bit
    actual=Counter();expected=Counter()
    for r in range(nr):
        m,base,first,label,n=struct.unpack_from('<IIHHB',raw,at+13*r);calls=[]
        for i in range(first,first+n):
            k,f,a,b=struct.unpack_from('<BBHH',raw,pat+6*i);calls.append((ids[k],base+a,base+b,f))
        include(actual,(txt(label),tuple(calls)),masks[m])
    offset=0
    for path in (older,year):
        book=json.loads(Path(path).read_bytes())
        for r in book['runs']:
            calls=tuple((int(k),a,b,int(ap)+2*(pk==dr==1)+4*(pk in (2,3) or dr in (2,3))) for k,a,b,pk,dr,ap in r['calls'])
            include(expected,(' '.join(t for t in (r['line'],r['number']) if t),calls),r['mask']<<offset)
        offset+=len(book['days'])
    assert offset==nd and actual==expected
    print(f'{sum(expected.values())} dated runs, including duplicates, agree on all calls and flags.')

if __name__=='__main__':check(*sys.argv[1:])
