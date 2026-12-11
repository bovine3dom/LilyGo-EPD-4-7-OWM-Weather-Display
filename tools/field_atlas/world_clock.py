#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a worldwide offline civil-clock index. See docs/world-clock.md."""
import argparse
from datetime import datetime, timezone
import hashlib
from pathlib import Path
import struct
import zipfile
import zlib
from zoneinfo import ZoneInfo
import ijson
import numpy as np
from rasterio.features import bounds, rasterize
from rasterio.transform import from_origin
from pack import write

SOURCE='2cdc6dc42de9afb4655a2bc1ab20e45d543b1c8d4fc01d8ac5ff018781728406'
RULES='76f36b09780cd03f8d0576d0208813395e01bbc9bd861e9bdeadb4db35721fda'
SINCE=946684800;UNTIL=2147483648;BITS=6;S=1<<BITS

def history(zone):
    z=ZoneInfo(zone)
    def offset(t):
        delta=datetime.fromtimestamp(t,timezone.utc).astimezone(z).utcoffset()
        sec=int(delta.total_seconds());assert sec%60==0
        return sec//60
    # The 1970 edition preserves distinct civil-clock histories across this range.
    result=[(SINCE,offset(SINCE))];prev=SINCE
    for t in range(SINCE+86400,UNTIL+86400,86400):
        t=min(t,UNTIL-1);m=offset(t)
        if m!=result[-1][1]:
            lo=prev;hi=t
            while hi-lo>1:
                mid=(lo+hi)//2
                if offset(mid)==result[-1][1]:lo=mid
                else:hi=mid
            result.append((hi,m))
        prev=t
    return tuple(result)

def compress_index(raw,out):
    data=raw.read_bytes();blob=struct.pack('<4sI',b'ZLB1',len(data))+zlib.compress(data,9)
    assert len(blob)<900*1024
    tmp=out.with_suffix('.compressed.tmp');tmp.write_bytes(blob);tmp.replace(out)
def build(source,out):
    with open(source,'rb') as f:assert hashlib.file_digest(f,'sha256').hexdigest()==SOURCE
    assert hashlib.sha256(Path('/usr/share/zoneinfo/tzdata.zi').read_bytes()).hexdigest()==RULES,'use IANA tzdb 2026f'
    h,w=180*S,360*S;a=np.zeros((h,w),np.uint16);names=['Etc/UTC']
    with zipfile.ZipFile(source) as z, z.open(next(n for n in z.namelist() if n.endswith('.json') or n.endswith('.geojson'))) as f:
        for feature in ijson.items(f,'features.item',use_float=True):
            geom=feature['geometry'];name=feature['properties']['tzid']
            if name not in names:names.append(name)
            x,y,r,t=bounds(geom);l=max(0,int(np.floor((x+180)*S)));u=max(0,int(np.floor((90-t)*S)))
            r=min(w,int(np.ceil((r+180)*S)));b=min(h,int(np.ceil((90-y)*S)))
            if r<=l or b<=u:continue
            chunk=a[u:b,l:r].copy()
            rasterize([(geom,names.index(name))],out=chunk,transform=from_origin(l/S-180,90-u/S,1/S,1/S))
            a[u:b,l:r]=chunk
    n=len(names);parts={'LIMT':struct.pack('<II',SINCE,UNTIL)};holes=int(np.count_nonzero(a==0))
    for k in range(BITS):
        ll,lr,bl,br=a[::2,::2],a[::2,1::2],a[1::2,::2],a[1::2,1::2]
        diff=(ll!=lr)|(ll!=bl)|(ll!=br);top=ll.copy()
        nodes,ids=np.unique(np.stack([v[diff] for v in (ll,lr,bl,br)],axis=1),axis=0,return_inverse=True)
        assert len(nodes)+n<65536
        top[diff]=ids+n;parts['NOD'+str(k)]=nodes.astype('<u2').tobytes();a=top
    assert a.shape==(180,360);parts['ROOT']=a.astype('<u2').tobytes()
    groups={};indices=bytearray();strs=bytearray()
    for name in names:
        times=history(name);group=groups.setdefault(times,len(groups))
        indices.extend(struct.pack('<HH',group,len(strs)));strs.extend(name.encode()+b'\0')
    records=bytearray();idx=[]
    for times in groups:
        idx.append(len(records)//6);records.extend(b''.join(struct.pack('<Ih',*r) for r in times))
    idx.append(len(records)//6)
    parts.update(ZONE=indices,NAME=strs,GRUP=struct.pack('<'+'H'*len(idx),*idx),TIME=records)
    raw=out.with_suffix('.raw.tmp');write(raw,parts);compress_index(raw,out);raw.unlink()
    print(f'{n} named zones; {len(groups)} offset histories; {len(records)//6} transitions; {holes} UTC fallback cells; {out.stat().st_size} bytes')
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('source',type=Path);p.add_argument('output',type=Path)
    args=p.parse_args();build(args.source,args.output)
