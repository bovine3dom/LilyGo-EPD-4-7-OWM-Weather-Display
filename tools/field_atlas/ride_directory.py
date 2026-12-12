#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build the badge stop directory from a checked local card edition. Keep the source edition intact."""
import argparse
import collections
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
from zlib import crc32

import card
from europe_names import text

LAYERS=('europe-stations','great-britain-times','irish-rail-times','northern-ireland-times')
PAGE=4096
ROW=struct.Struct('<ii40s')  # E5 platform centre and display name, indexed by site number
CAP=(PAGE-16)//ROW.size
ENTRY=struct.Struct('<32s32sIII4iI')


def pages(f,header,table,width):
    start,n,w,cap=struct.unpack_from('<IIHH',header,104+12*table)
    if w!=width or cap!=4080//width:raise ValueError('Station record size')
    seed=crc32(header[:-4]);f.seek(start*PAGE)
    for i in range(0,n,cap):
        block=f.read(PAGE);count=min(cap,n-i)
        if (len(block)!=PAGE or block[:12]!=struct.pack('<4sIHH',b'RNP1',start+i//cap,table,count)
                or crc32(block[:-4],seed)!=int.from_bytes(block[-4:],'little')):
            raise ValueError('Station table checksum or page address')
        yield block[12:12+count*width]


def sites(f,header):
    sums=collections.defaultdict(lambda:[0,0,0])
    for block in pages(f,header,1,12):
        for lat,lon,site in struct.iter_unpack('<iiI',block):
            v=sums[site];v[0]+=lat;v[1]+=lon;v[2]+=1
    words=b''.join(pages(f,header,8,1));names=[]
    for block in pages(f,header,2,24):
        for _,k,*_rest in struct.iter_unpack('<6I',block):
            if k>=len(words) or not 1<=words[k]<=95 or k+1+words[k]>len(words):raise ValueError('Station name size')
            names.append(words[k+1:k+1+words[k]].decode('utf-8'))
    if max(sums,default=-1)>=len(names):raise ValueError('Platform site')
    # Transliterate unsupported scripts on the build host. Keep accented letters that the panel can draw.
    raw='\n'.join(names)+'\n'
    ascii_names=subprocess.run(['uconv','-x','Any-Latin; Latin-ASCII'],input=raw.encode(),stdout=subprocess.PIPE,check=True).stdout.decode().split('\n')
    if len(ascii_names)!=len(names)+1:raise ValueError('Station transliteration count')
    result=[]
    for i,name in enumerate(names):
        y,x,n=sums[i];label=text(name,ascii_names[i]) or b'?'
        result.append(ROW.pack(round(y/n) if n else 0,round(x/n) if n else 0,label))
    return result


def build(root,edition,index,stops,extra=None):
    extra=extra or {}
    layers=LAYERS+tuple(k for k in ('trenitalia-times',) if k in edition['layers'] or k in extra)
    length=((48+ENTRY.size*len(layers)+511)//512)*512
    body=bytearray(length);struct.pack_into('<4sHH',body,0,b'RDI1',len(layers),CAP)
    stats={};page=0;digest=hashlib.sha256()
    with stops.open('wb') as out:
        for slot,key in enumerate(layers):
            ref=edition['layers'][key];h=ref['sha256']
            with extra.get(key,card.object_at(root,h)).open('rb') as f:
                head=f.read(PAGE);seed=crc32(head[:-4])
                if (head[:4] not in (b'RNS2',b'RNC1',b'RNC2') or len(head)!=PAGE or seed!=int.from_bytes(head[-4:],'little')):
                    raise ValueError('Timetable header')
                rows=sites(f,head)
            bounds=struct.unpack_from('<4i',head,40)
            ENTRY.pack_into(body,48+ENTRY.size*slot,bytes.fromhex(h),head[8:40],ref['bytes'],page,len(rows),*bounds,seed)
            stats[key]={'sites':len(rows),'first_page':page,'source':head[8:40].hex()}
            for i in range(0,len(rows),CAP):
                block=bytearray(PAGE);chunk=b''.join(rows[i:i+CAP]);block[12:12+len(chunk)]=chunk
                struct.pack_into('<4sIHH',block,0,b'RDS1',page,slot,len(chunk)//ROW.size)
                struct.pack_into('<I',block,PAGE-4,crc32(block[:-4],seed))
                out.write(block);digest.update(block);page+=1
    struct.pack_into('<I32s',body,8,page,digest.digest());index.write_bytes(body)
    return stats


def stage(source,target,generation,trenitalia=None):
    root=source/'FIELDATLAS';old=card.editions(root)
    if not old or old[0][0]!=generation:raise ValueError('Check the input generation and checksums')
    if target.exists():raise ValueError('Select a new output directory')
    _,slot,base=old[0];target.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        work=Path(tmp);index=work/'ride-index';stops=work/'ride-stops'
        extra={}
        if trenitalia:
            extra['trenitalia-times']=trenitalia
            extra['trenitalia-credits']=Path(__file__).resolve().parents[2]/'examples/field-atlas/europe/trenitalia.md'
        layers={**base['layers']}
        for key,f in extra.items():
            layers[key]={'bytes':f.stat().st_size,'sha256':card.digest(f)}
        stats=build(root,{'layers':layers},index,stops,extra)
        # Publish one transferable generation. Share immutable data objects on this filesystem.
        dest=work/'card'/'FIELDATLAS';dest.mkdir(parents=True)
        extra.update({'ride-index':index,'ride-stops':stops})
        for key,f in (('ride-index',index),('ride-stops',stops)):
            layers[key]={'bytes':f.stat().st_size,'sha256':card.digest(f)}
        for key,ref in layers.items():
            h=ref['sha256'];p=card.object_at(dest,h);p.parent.mkdir(parents=True,exist_ok=True)
            if not p.exists():p.hardlink_to(extra.get(key,card.object_at(root,h)))
        release={**base,'generation':generation+1,'layers':layers};sha=hashlib.sha256(card.body(release)).hexdigest()
        manifest=card.body({'edition':release,'sha256':sha})+b'\n'
        if len(manifest)>16384:raise ValueError('Badge manifest size')
        (dest/f'edition{1-slot}.json').write_bytes(manifest)
        if card.editions(dest)!=[(generation+1,1-slot,release)]:raise ValueError('Output verification')
        (work/'card').rename(target)
    return dict(generation=generation+1,sha256=sha,objects=len(layers),bytes=sum(r['bytes'] for r in layers.values()),tables=stats)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('source',type=Path);p.add_argument('target',type=Path)
    p.add_argument('--generation',type=int,required=True)
    p.add_argument('--trenitalia',type=Path,help='Trenitalia station file with operator calendars')
    a=p.parse_args()
    print(json.dumps(stage(a.source,a.target,a.generation,a.trenitalia),indent=2))
